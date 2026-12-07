pragma ComponentBehavior: Bound

import Core
import QtQuick
import Vision
import Hearing
import Skills
import qml 1.0

Item {
    id: root

    // How crossed the eyes should be, from 0 to 1: nothing while the face
    // being followed is `KSettings.crossEyeDistance` or more from the screen,
    // rising to fully crossed as the face reaches the screen.
    readonly property real crossEyeTarget: {
        const limit = KSettings.crossEyeDistance;
        const distance = tracker.attentionScreenDistance;
        if (!root.faceTrackingActive || !tracker.faceDetected || limit <= 0 || distance < 0 || distance >= limit) {
            return 0;
        }
        return 1 - distance / limit;
    }
    readonly property alias faceTracker: tracker
    readonly property alias speechRecognizer: recognizer

    // Face tracking properties
    readonly property bool faceTrackingActive: tracker.enabled && tracker.following
    // How long a press on the face lasts before it counts as `held`.
    readonly property int holdDuration: 3000
    // Angry, until the next press or touch: the rig's angry blend at full,
    // with `Meows.angrySound` playing over and over.
    property bool isAngry: false
    // How far the face is blended towards angry, easing between 0 and 1 in
    // the time the rig's animations take to blend in.
    property real angerLevel: root.isAngry ? 1 : 0
    // A meow, or the pleasing face of a greeting, is playing.
    readonly property bool isReacting: rig.playing === "meow" || rig.playing === "pleasing"
    // Asleep while the models are stopped and only motion is looked for.
    readonly property bool isSleeping: tracker.enabled && tracker.watching
    readonly property bool isWinking: rig.playing === "wink_left" || rig.playing === "wink_right"
    // A picture from `Images` is shown in place of the face.
    readonly property bool isShowingImage: Images.shown.toString() !== ""
    // How long the eyes stay on the side where somebody was last seen before
    // they look straight ahead again.
    readonly property int lookAheadDelay: Math.round(KSettings.lookAheadAfterSeconds * 1000)
    // The turn towards somebody, in degrees, at which the pupils go as far as
    // they can: the edge of the camera's view.
    readonly property real fullTurn: Math.max(1, tracker.effectiveFieldOfView / 2)
    // How quickly the drawn pupils catch up with the target angles, in
    // seconds: the time to cover a little more than half the way. A fraction
    // of the gap between two analysis passes, so a pupil has nearly arrived
    // when the next position comes in, and it keeps its speed through that
    // update instead of stopping on each one.
    readonly property real pupilSmoothTime: Math.max(0.03, Math.min(0.08, 0.4 / Math.max(1, tracker.updateHz)))

    // Where the pupils are drawn, chasing the target angles below.
    property real shownCrossEye: 0
    property real shownCrossEyeVelocity: 0
    property real shownLeftRightAngle: 90
    property real shownUpDownAngle: 90
    property real shownLeftRightVelocity: 0
    property real shownUpDownVelocity: 0

    // Properties for synchronization
    property real targetLeftRightAngle: 90
    property real targetUpDownAngle: 90

    // Where each pupil aims, across and down the picture: the direction is
    // the way it moves, and a length of 1 takes it as far as it can go that
    // way while its eye's rim stays closed around it. Both turn with the gaze,
    // an angle of 0 or 180 taking them all the way, and each turns in
    // towards the nose as the eyes cross. The picture's left eye is the
    // face's right one.
    readonly property real gazeAim: (root.shownLeftRightAngle - 90) / 90
    readonly property real upDownAim: (root.shownUpDownAngle - 90) / 90
    readonly property point leftPupilAim: Qt.point(root.gazeAim + root.shownCrossEye, root.upDownAim)
    readonly property point rightPupilAim: Qt.point(root.gazeAim - root.shownCrossEye, root.upDownAim)
    // The bones that move the pupils. Both share one reach, the offsets that
    // keep either eye's rim closed, so the two look the same way to the
    // pixel.
    readonly property list<string> pupilBones: ["eye_n_R", "eye_n_L"]

    // A press, touch or left button, kept on the face for `holdDuration`. The
    // way to reach the control panel on a screen with no keyboard.
    signal held

    // One step of a critically damped spring from `current` towards `target`,
    // `dt` seconds long. Returns the new position and velocity. The velocity
    // carries over from one target to the next, which is what turns a few
    // positions a second into one continuous movement, and the time to arrive
    // is the same for a long move as for a short one, so smoothing never slows
    // a jump to somebody else.
    function chase(current, velocity, target, dt) {
        const omega = 2 / root.pupilSmoothTime;
        const x = omega * dt;
        const decay = 1 / (1 + x + 0.48 * x * x + 0.235 * x * x * x);
        const offset = current - target;
        const pull = (velocity + omega * offset) * dt;
        return [target + (offset + pull) * decay, (velocity - omega * pull) * decay];
    }

    // Everybody the gallery names in this pass, by face or by body.
    function identitiesInView() {
        const seen = [];
        for (const face of tracker.faces) {
            if (face.known) {
                seen.push(face.identity);
            }
        }
        for (const person of tracker.people) {
            if (person.known && person.identity) {
                seen.push(person.identity);
            }
        }
        return seen;
    }

    // Straight ahead, as if somebody had just stepped in front. Eyes that
    // move blink, and the pupils jump to the centre in the frame the eyes
    // close, so the blink hides the move. The next blink is a full wait from
    // this one. A face asleep or playing a montage keeps the eyes it has,
    // and the pupils glide there as they do towards a person.
    function lookAhead() {
        const moving = root.targetLeftRightAngle !== 90 || root.targetUpDownAngle !== 90;
        if (moving) {
            blinker.blink();
        }
        if (moving && blinker.closed && rig.playing === "") {
            root.shownLeftRightAngle = 90;
            root.shownUpDownAngle = 90;
            root.shownLeftRightVelocity = 0;
            root.shownUpDownVelocity = 0;
        }
        root.targetLeftRightAngle = 90;
        root.targetUpDownAngle = 90;
    }

    // `animation` at its own timing, with a sound from `Meows`. A meow or a
    // greeting already playing carries on.
    function react(animation) {
        if (root.isReacting) {
            return;
        }
        rig.play(animation);
        meowPlayer.play(Meows.pick());
    }

    // The meow of a touch, a click or the name heard.
    function meow() {
        root.react("meow");
    }

    // The pleasing face, for somebody seen again after a long time.
    function greet() {
        root.react("pleasing");
    }

    // Moves each pupil, the inner edge of an open eye's rim, to where it
    // aims, in whole pixels of the picture: a pupil moved by part of a pixel
    // would change its outline at every step.
    function placePupils() {
        if (rig.pictureSize.width <= 0) {
            return;
        }
        const left = rig.pupilOffset(root.pupilBones, root.leftPupilAim.x, root.leftPupilAim.y);
        const right = rig.pupilOffset(root.pupilBones, root.rightPupilAim.x, root.rightPupilAim.y);
        rig.setBoneOffset("eye_n_R", rig.pictureOffset(left.x, left.y));
        rig.setBoneOffset("eye_n_L", rig.pictureOffset(right.x, right.y));
    }

    // Eyes closed for as long as the face sleeps. Whatever else is playing
    // plays out first, and the eyes close again once nothing is.
    function showSleep() {
        if (!root.isSleeping) {
            rig.stop("sleep");
        } else if (rig.playing === "") {
            rig.play("sleep", true);
        }
    }

    // One eye closed, on a side picked at random, until `stopWinking`. The
    // eye closes fully however soon `stopWinking` follows, and opens again
    // from there.
    function startWinking() {
        if (root.isReacting) {
            return;
        }
        rig.play(Math.random() < 0.5 ? "wink_left" : "wink_right", true);
    }

    function stopWinking() {
        rig.stop("wink_left");
        rig.stop("wink_right");
    }

    // The rig's `anim` clip: the blink loop with the mouth opened once, at
    // its own timing.
    function playAnim() {
        if (root.isReacting) {
            return;
        }
        rig.play("anim");
    }

    function becomeAngry() {
        if (root.isAngry) {
            return;
        }
        root.stopWinking();
        root.isAngry = true;
        angryPlayer.play(Meows.angrySound);
    }

    function calmDown() {
        root.isAngry = false;
        angryPlayer.stop();
    }

    // Ends what a press or a touch ends: the angry face and a shown picture.
    // True when there was something to end, and the press does nothing else.
    function dismiss() {
        if (!root.isAngry && !root.isShowingImage) {
            return false;
        }
        root.calmDown();
        Images.hide();
        return true;
    }

    // What a press of `button` does, from the mouse or from `Remote`. The
    // left button meows like a touch, the middle one shows the pleasing face
    // of a greeting, the right one starts a wink, the back button (mouse 4)
    // turns the face angry, and the forward button (mouse 5) plays the rig's
    // `anim` clip. A press that ends the angry face or a shown picture does
    // nothing else, and returns false.
    function press(button) {
        if (root.dismiss()) {
            return false;
        }
        if (button === Qt.BackButton) {
            root.becomeAngry();
        } else if (button === Qt.ForwardButton) {
            root.playAnim();
        } else if (button === Qt.RightButton) {
            root.startWinking();
        } else if (button === Qt.MiddleButton) {
            root.greet();
        } else {
            root.meow();
        }
        return true;
    }

    // The right button held for `seconds`. A wink already showing lasts
    // until `seconds` from now instead.
    function winkFor(seconds) {
        if (root.isWinking || root.press(Qt.RightButton)) {
            winkTimer.interval = Math.round(seconds * 1000);
            winkTimer.restart();
        }
    }

    visible: true

    Behavior on angerLevel {
        NumberAnimation {
            duration: 100
        }
    }

    onAngerLevelChanged: rig.setInput("angry", root.angerLevel)
    onIsSleepingChanged: root.showSleep()
    onLeftPupilAimChanged: root.placePupils()
    onRightPupilAimChanged: root.placePupils()

    Component.onCompleted: {
        root.targetLeftRightAngle = KSettings.leftRightAngle;
        root.targetUpDownAngle = KSettings.upDownAngle;
        root.shownLeftRightAngle = root.targetLeftRightAngle;
        root.shownUpDownAngle = root.targetUpDownAngle;
    }

    // Runs only while the pupils are away from their target, once per frame
    // drawn, so their movement is as smooth as the display whatever the
    // analysis rate is.
    FrameAnimation {
        id: pupilChase

        // Close enough to stop, in degrees and degrees per second. A tenth of
        // a degree is far below a pixel of pupil travel.
        readonly property real settled: 0.1
        // The same for how crossed the eyes are, as a share of the full turn.
        readonly property real settledCrossEye: 0.005

        running: root.shownLeftRightAngle !== root.targetLeftRightAngle || root.shownUpDownAngle !== root.targetUpDownAngle || root.shownCrossEye !== root.crossEyeTarget

        onRunningChanged: {
            if (!running) {
                root.shownLeftRightVelocity = 0;
                root.shownUpDownVelocity = 0;
                root.shownCrossEyeVelocity = 0;
            }
        }
        onTriggered: {
            // A stalled frame is not a reason to jump.
            const dt = Math.min(pupilChase.frameTime, 0.05);
            const leftRight = root.chase(root.shownLeftRightAngle, root.shownLeftRightVelocity, root.targetLeftRightAngle, dt);
            const upDown = root.chase(root.shownUpDownAngle, root.shownUpDownVelocity, root.targetUpDownAngle, dt);
            const crossEye = root.chase(root.shownCrossEye, root.shownCrossEyeVelocity, root.crossEyeTarget, dt);
            const done = Math.abs(leftRight[0] - root.targetLeftRightAngle) < pupilChase.settled && Math.abs(upDown[0] - root.targetUpDownAngle) < pupilChase.settled && Math.abs(leftRight[1]) < pupilChase.settled && Math.abs(upDown[1]) < pupilChase.settled && Math.abs(crossEye[0] - root.crossEyeTarget) < pupilChase.settledCrossEye && Math.abs(crossEye[1]) < pupilChase.settledCrossEye;
            if (done) {
                root.shownLeftRightAngle = root.targetLeftRightAngle;
                root.shownUpDownAngle = root.targetUpDownAngle;
                root.shownCrossEye = root.crossEyeTarget;
                return;
            }
            root.shownLeftRightVelocity = leftRight[1];
            root.shownUpDownVelocity = upDown[1];
            root.shownCrossEyeVelocity = crossEye[1];
            root.shownLeftRightAngle = leftRight[0];
            root.shownUpDownAngle = upDown[0];
            root.shownCrossEye = crossEye[0];
        }
    }

    // Synchronize eye angles with settings
    PropertySynchronizer {
        id: leftRightSync

        sourceObject: root
        sourceProperty: "targetLeftRightAngle"
        targetObject: KSettings
        targetProperty: "leftRightAngle"

        onValueBounced: (object, prop) => {
            console.log("LeftRight value bounced for", prop);
        }
    }

    PropertySynchronizer {
        id: upDownSync

        sourceObject: root
        sourceProperty: "targetUpDownAngle"
        targetObject: KSettings
        targetProperty: "upDownAngle"

        onValueBounced: (object, prop) => {
            console.log("UpDown value bounced for", prop);
        }
    }

    // Closes the eyes every few seconds, at random. A face asleep already has
    // them closed.
    Blinker {
        id: blinker

        running: !root.isSleeping
    }

    // Silent until a sound is added to `Meows`: an empty URL only stops.
    VoicePlayer {
        id: meowPlayer
    }

    VoicePlayer {
        id: angryPlayer

        loops: true
    }

    SpeechRecognizer {
        id: recognizer

        enabled: KSettings.speechRecognitionEnabled // Add this setting to KSettings.qml

        onKerfurHeard: root.meow()

        onSentenceRecognized: (text, confidence) => {
            console.log("Heard:", text, "with confidence:", confidence);
        }

        // Everything heard goes to the skills, whoever said it. What a rank
        // decides is not whether somebody is listened to but whether what they
        // said is allowed to act, and that decision belongs to the trigger
        // rather than to this connection.
        onUtteranceReady: (text, confidence, speaker, priority, authorised) => {
            Skills.hear(text, speaker, priority, authorised);
        }
    }

    FaceTracker {
        id: tracker

        analysisMaxSide: KSettings.analysisMaxSide
        cameraHeight: KSettings.cameraHeight
        cameraId: KSettings.cameraId
        cameraTilt: KSettings.cameraTilt
        detectionConfidence: KSettings.faceConfidence
        enabled: KSettings.faceTrackingEnabled
        expressionEnabled: KSettings.expressionEnabled
        fieldOfView: KSettings.fieldOfView
        handConfidence: KSettings.handConfidence
        idleAfterSeconds: KSettings.idleAfterSeconds
        idleWatch: KSettings.idleWatch
        identityThreshold: KSettings.identityThreshold
        keypointConfidence: KSettings.keypointConfidence
        loneStrangerHands: KSettings.loneStrangerHands
        objectConfidence: KSettings.objectConfidence
        palmConfidence: KSettings.palmConfidence
        personConfidence: KSettings.personConfidence
        previewMaxSide: KSettings.previewMaxSide
        probeSeconds: KSettings.probeSeconds
        requestedResolution: KSettings.captureResolution
        screenOffset: KSettings.screenOffset
        trackingSmoothing: KSettings.trackingSmoothing
        updateHz: KSettings.visionUpdateHz
        wakePercent: KSettings.wakePercent
        watchHz: KSettings.watchHz

        onEnabledChanged: {
            if (!enabled) {
                // Return to center when face tracking is disabled
                lookAheadTimer.stop();
                centerReturnTimer.start();
            }
        }
        onFacesChanged: greeter.see(root.identitiesInView())
        onErrorStringChanged: {
            if (errorString !== "") {
                console.warn("FaceTracker error:", errorString);
            }
        }
        // The tracker gives the turn from the centre of the screen to the
        // person followed, in degrees, with its jitter filtered. 90 is
        // straight ahead on both axes, and the pupils go all the way at a
        // turn of `fullTurn`. `pupilChase` moves the drawn pupils there.
        onGazeChanged: {
            if (tracker.following && tracker.enabled) {
                root.targetLeftRightAngle = Math.max(0, Math.min(180, 90 + tracker.gazeYaw / root.fullTurn * 90));
                root.targetUpDownAngle = Math.max(0, Math.min(180, 90 + tracker.gazePitch / root.fullTurn * 90));
            }
        }
        // Somebody lost is looked for where they were last seen, for
        // `lookAheadDelay`, and then the eyes look straight ahead.
        onFollowingChanged: {
            if (following) {
                lookAheadTimer.stop();
                centerReturnTimer.stop();
            } else if (tracker.enabled) {
                centerReturnTimer.stop();
                lookAheadTimer.restart();
            } else {
                lookAheadTimer.stop();
                centerReturnTimer.start();
            }
        }
    }

    Timer {
        id: lookAheadTimer

        interval: root.lookAheadDelay
        repeat: false

        onTriggered: {
            if (tracker.enabled && !tracker.following) {
                root.lookAhead();
            }
        }
    }

    // Greets people the gallery knows when they come back after a long time
    // away. Time asleep counts several times over.
    Greeter {
        id: greeter

        asleep: root.isSleeping
        enabled: KSettings.greetingEnabled
        greetAfterHours: KSettings.greetAfterHours
        sleepFactor: KSettings.sleepTimeFactor

        onGreeted: root.greet()
    }

    // Timer to handle face tracking loss - keeps eyes at last position instead of centering
    Timer {
        id: centerReturnTimer

        readonly property int maxSteps: 20
        property int steps: 0

        interval: 100
        repeat: true
        running: false

        onRunningChanged: {
            if (running) {
                steps = 0;
            }
        }
        onTriggered: {
            // Only return to center if face tracking is disabled
            if (!tracker.enabled && steps < maxSteps) {
                const centerAngle = 90;
                const currentLeftRight = root.targetLeftRightAngle;
                const currentUpDown = root.targetUpDownAngle;

                const returnSpeed = 0.1;
                root.targetLeftRightAngle = currentLeftRight + (centerAngle - currentLeftRight) * returnSpeed;
                root.targetUpDownAngle = currentUpDown + (centerAngle - currentUpDown) * returnSpeed;

                steps++;

                // Stop when close enough to center
                if (Math.abs(root.targetLeftRightAngle - centerAngle) < 1 && Math.abs(root.targetUpDownAngle - centerAngle) < 1) {
                    stop();
                    steps = 0;
                }
            } else {
                // Face tracking is still enabled, just stop the timer and maintain position
                stop();
                steps = 0;
            }
        }
    }

    // What the LED screen lights: the face, and the marks of a sleeping face
    // beside it, laid over the picture, or a picture from `Images` in their
    // place.
    Item {
        id: faceLayer

        // Item pixels across one pixel of the picture.
        readonly property real pixel: faceLayer.width / Math.max(1, rig.pictureSize.width)

        height: ledScreen.pictureRect.height
        width: ledScreen.pictureRect.width
        x: ledScreen.pictureRect.x
        y: ledScreen.pictureRect.y

        FaceRig {
            id: rig

            anchors.fill: parent
            animationFiles: ["qrc:/assets/face/clips.json"]
            // Two held poses in place of the rig's own loop, which blinks
            // every five seconds.
            baseAnimation: blinker.closed ? "closed" : "open"
            source: "qrc:/assets/face/rig.json"
            visible: !root.isShowingImage

            onFinished: root.showSleep()
            // Loading clears every offset and animation.
            onLoaded: {
                root.placePupils();
                rig.setInput("angry", root.angerLevel);
                root.showSleep();
            }
        }

        // Three z's rising from above the picture's right eye into the empty
        // corner, each growing and fading as it goes, a third of a cycle
        // apart.
        Item {
            id: sleepMarks

            // Where each mark starts and ends, and its size there, in pixels of
            // the picture.
            readonly property point rise: Qt.point(99, 34)
            readonly property point peak: Qt.point(122, 8)
            readonly property real smallest: 4
            readonly property real largest: 9
            readonly property real stroke: 1.6
            readonly property int count: 3
            // Milliseconds for one mark to rise all the way.
            readonly property int period: 4200
            property real cycle: 0

            anchors.fill: parent
            opacity: root.isSleeping && rig.playing === "sleep" && !root.isShowingImage ? 1 : 0
            visible: sleepMarks.opacity > 0

            Behavior on opacity {
                NumberAnimation {
                    duration: 400
                }
            }

            // Fifteen steps a second. A step moves a mark by less than one LED
            // cell, and a face that is asleep has no reason to redraw the
            // screen at the display rate.
            Timer {
                id: sleepMarkStep

                interval: 66
                repeat: true
                running: sleepMarks.visible

                onTriggered: sleepMarks.cycle = (sleepMarks.cycle + sleepMarkStep.interval / sleepMarks.period) % 1
            }

            Repeater {
                model: sleepMarks.count

                // A z the size of the largest mark, scaled down, so its
                // geometry is built once and only moved.
                Item {
                    id: mark

                    required property int index

                    // How far this mark is along its rise, from 0 to 1.
                    readonly property real progress: (sleepMarks.cycle + mark.index / sleepMarks.count) % 1
                    readonly property real side: sleepMarks.largest * faceLayer.pixel
                    readonly property real thickness: sleepMarks.stroke * faceLayer.pixel

                    height: mark.side
                    opacity: Math.sin(Math.PI * mark.progress)
                    scale: (sleepMarks.smallest + (sleepMarks.largest - sleepMarks.smallest) * mark.progress) / sleepMarks.largest
                    width: mark.side
                    // A slight sway, so the marks drift rather than slide.
                    x: faceLayer.pixel * (sleepMarks.rise.x + (sleepMarks.peak.x - sleepMarks.rise.x) * mark.progress + 1.5 * Math.sin(2 * Math.PI * mark.progress)) - mark.side / 2
                    y: faceLayer.pixel * (sleepMarks.rise.y + (sleepMarks.peak.y - sleepMarks.rise.y) * mark.progress) - mark.side / 2

                    Rectangle {
                        color: "white"
                        height: mark.thickness
                        radius: mark.thickness / 2
                        width: mark.side
                    }

                    Rectangle {
                        anchors.centerIn: parent
                        color: "white"
                        height: mark.thickness
                        radius: mark.thickness / 2
                        rotation: -45
                        width: Math.SQRT2 * (mark.side - mark.thickness) + mark.thickness
                    }

                    Rectangle {
                        color: "white"
                        height: mark.thickness
                        radius: mark.thickness / 2
                        width: mark.side
                        y: mark.side - mark.thickness
                    }
                }
            }
        }

        // The picture `Images` shows, in place of the face, whole and centred
        // on the screen. It is decoded at the size the LED screen captures,
        // so a large file costs no more than a small one once loaded.
        Image {
            id: shownImage

            anchors.fill: parent
            asynchronous: true
            cache: false
            fillMode: Image.PreserveAspectFit
            smooth: true
            source: Images.shown
            sourceSize: ledScreen.captureSize
            visible: root.isShowingImage

            onStatusChanged: {
                if (shownImage.status === Image.Error) {
                    console.warn("Face: cannot show", shownImage.source);
                    Images.hide();
                }
            }
        }
    }

    LedScreen {
        id: ledScreen

        anchors.fill: parent
        source: faceLayer
        // An image has its own density: every LED shows its own part of it.
        ledScreenPixelDensity: root.isShowingImage ? KSettings.ledScreenImagePixelDensity : KSettings.ledScreenPixelDensity
        sourceSize: rig.pictureSize
        trueColour: root.isShowingImage
    }

    Timer {
        id: holdTimer

        interval: root.holdDuration
        repeat: false

        onTriggered: root.held()
    }

    // Ends a wink from `winkFor`, unless the right button now holds it.
    Timer {
        id: winkTimer

        repeat: false

        onTriggered: {
            if (!(gazeArea.pressedButtons & Qt.RightButton)) {
                root.stopWinking();
            }
        }
    }

    // A touch calms an angry face and puts away a shown picture, and meows
    // otherwise.
    MultiPointTouchArea {
        id: touchArea

        anchors.fill: parent

        onCanceled: holdTimer.stop()
        onPressed: {
            if (root.dismiss()) {
                return;
            }
            root.meow();
            holdTimer.restart();
        }
        onReleased: holdTimer.stop()
    }

    // The pupils follow the pointer while no one is being followed. A press
    // does what `press` says, and the right button winks for as long as it
    // is held.
    MouseArea {
        id: gazeArea

        property bool maintainPosition: tracker.enabled && !tracker.following
        property bool useFaceTracking: tracker.enabled && tracker.following

        acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton | Qt.BackButton | Qt.ForwardButton
        anchors.fill: parent
        cursorShape: KSettings.showControls ? Qt.ArrowCursor : Qt.BlankCursor
        hoverEnabled: !useFaceTracking && !maintainPosition
        propagateComposedEvents: false

        onCanceled: {
            holdTimer.stop();
            root.stopWinking();
        }
        // The wink ends once the right button is up, whether or not its
        // release reached this area.
        onPressedButtonsChanged: {
            if (!(gazeArea.pressedButtons & Qt.RightButton)) {
                root.stopWinking();
            }
        }
        onMouseXChanged: {
            if (!useFaceTracking && !maintainPosition && !root.isSleeping && gazeArea.containsMouse) {
                root.targetLeftRightAngle = (gazeArea.mouseX / gazeArea.width) * 180;
            }
        }
        onMouseYChanged: {
            if (!useFaceTracking && !maintainPosition && !root.isSleeping && gazeArea.containsMouse) {
                root.targetUpDownAngle = (gazeArea.mouseY / gazeArea.height) * 180;
            }
        }
        onPressed: mouse => {
            mouse.accepted = true;
            if (!root.press(mouse.button)) {
                return;
            }
            if (mouse.button === Qt.LeftButton) {
                holdTimer.restart();
            } else if (mouse.button === Qt.BackButton) {
                holdTimer.stop();
            }
        }
        onReleased: mouse => {
            if (mouse.button === Qt.RightButton) {
                root.stopWinking();
            } else if (mouse.button === Qt.LeftButton) {
                holdTimer.stop();
            }
            mouse.accepted = true;
        }
    }
}
