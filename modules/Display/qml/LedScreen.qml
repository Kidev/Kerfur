import QtQuick
import Display
import qml 1.0

/// The face drawn as an LED panel: the screen fills this item, and `source` is
/// lit on it at `pictureRect`, which the caller lays `source` over.
///
/// The picture is `sourceSize` pixels, and every one of them is
/// `ledScreenPixelDensity` cells across and as many down. The picture is as
/// large as the item allows with square cells, and centred: on a screen wider
/// than the picture it fills the height, and the other way round. The cell
/// pitch need not be a whole number of device pixels; each device pixel is
/// filtered over the cells it covers. Unlit cells repeat from the picture out
/// to every edge of the item, and a cell an edge cuts through is drawn in
/// part. The picture itself is never stretched: `source` is captured at
/// `supersample` texels per picture pixel, a pixel lights fully once three of
/// its sixteen texels are face (shaders/ledfade.frag), and every cell of a
/// pixel is lit alike.
///
/// With `trueColour`, every cell is sampled on its own and lit in the average
/// colour of its part of `source`, so the density sets how much detail the
/// screen shows, and the glow takes the colours of the cells: the way to show
/// a picture that is more than a white face.
///
/// A cell that the picture lights comes on over `ledScreenFadeIn` and one it
/// leaves goes dark over `ledScreenFadeOut`. The panel redraws on its own only
/// while a cell is still on its way.
Item {
    id: root

    property real blurMultiplier: KSettings.blurMultiplier
    /// Cells across and down the picture.
    readonly property size cells: Qt.size(root.pictureCells.width * root.density, root.pictureCells.height * root.density)
    /// Cells across and down one pixel of the picture: `ledScreenPixelDensity`,
    /// lowered while it would make a cell narrower than a device pixel.
    readonly property int density: Math.max(1, Math.min(Math.round(root.ledScreenPixelDensity), Math.floor(root.largestPixel / root.devicePixel)))
    /// One device pixel, in item pixels.
    readonly property real devicePixel: 1 / Math.max(1, Screen.devicePixelRatio)
    property int glowBlendMode: KSettings.glowBlendMode
    property real glowBloom: KSettings.glowBloom
    property real glowBlurAmount: KSettings.glowBlurAmount
    property color glowColor: KSettings.glowColor
    property real glowMaxBrightness: KSettings.glowMaxBrightness
    /// The largest a pixel of the picture can be drawn with the whole picture
    /// on the item, in item pixels.
    readonly property real largestPixel: Math.min(root.width / root.pictureCells.width, root.height / root.pictureCells.height)
    /// Milliseconds a cell takes to come on fully from dark; 0 is at once.
    property int ledScreenFadeIn: KSettings.ledScreenFadeIn
    /// Milliseconds a cell takes to go dark from fully lit; 0 is at once.
    property int ledScreenFadeOut: KSettings.ledScreenFadeOut
    property color ledScreenLedColor: KSettings.glowColor
    /// How bright a stripe that is off still looks, from 0 to 1.
    property real ledScreenOffLevel: KSettings.ledScreenOffLevel
    /// Cells across and down every pixel of the picture, at least 1.
    property int ledScreenPixelDensity: KSettings.ledScreenPixelDensity
    /// Height of the dark line between two rows, as a fraction of the cell.
    property real ledScreenRowGap: KSettings.ledScreenRowGap
    /// Width of the dark line between two stripes, as a fraction of the cell.
    property real ledScreenStripeGap: KSettings.ledScreenStripeGap
    /// How far a bright stripe washes towards white at its core, from 0 to 1.
    property real ledScreenWhiteCore: KSettings.ledScreenWhiteCore
    readonly property size pictureCells: Qt.size(Math.max(1, Math.round(root.sourceSize.width)), Math.max(1, Math.round(root.sourceSize.height)))
    /// Where the picture sits, in this item's coordinates.
    readonly property rect pictureRect: {
        const pictureWidth = root.pitch * root.cells.width;
        const pictureHeight = root.pitch * root.cells.height;
        return Qt.rect((root.width - pictureWidth) / 2, (root.height - pictureHeight) / 2, pictureWidth, pictureHeight);
    }
    /// Cell pitch in item pixels.
    readonly property real pitch: Math.max(root.devicePixel, root.largestPixel / root.density)
    property Item source: null
    /// Pixels across and down the picture `source` shows.
    property size sourceSize: Qt.size(1, 1)
    /// Texels captured across and down one sample. Keep it equal to
    /// `supersample` in shaders/ledfade.frag, which counts them.
    readonly property int supersample: 4
    /// Samples across and down the picture: one per pixel for the face, whose
    /// cells of one pixel light alike, and one per cell in `trueColour`.
    readonly property size sampledCells: root.trueColour ? root.cells : root.pictureCells
    /// The size `source` is captured at, `supersample` texels across each
    /// sample. At the largest density this is 4096 texels across.
    readonly property size captureSize: Qt.size(root.sampledCells.width * root.supersample, root.sampledCells.height * root.supersample)
    /// Lights every pixel in its own colour rather than in the LED colour.
    property bool trueColour: false

    Component.onCompleted: fadeClock.wake()
    onCellsChanged: fadeClock.wake()
    onTrueColourChanged: fadeClock.wake()

    // The picture, `supersample` texels across each sample.
    ShaderEffectSource {
        id: scaledSource

        hideSource: true
        smooth: false
        sourceItem: root.source
        textureSize: root.captureSize
    }

    // One step of every cell towards the picture, drawn into `shownLevelsSource`.
    ShaderEffect {
        id: fadeStepEffect

        readonly property real fadeIn: root.ledScreenFadeIn / 1000
        readonly property real fadeOut: root.ledScreenFadeOut / 1000
        property real fadeStep: 0
        readonly property size pictureCells: root.sampledCells
        readonly property var shownLevels: shownLevelsSource
        readonly property var targetLevels: scaledSource
        readonly property real trueColour: root.trueColour ? 1 : 0

        blending: false
        fragmentShader: '/shaders/ledfade.frag.qsb'
        height: root.cells.height
        width: root.cells.width
    }

    // How lit each cell is, kept from one step to the next. It is redrawn only
    // when `fadeClock` asks: a live source that reads itself redraws, and so
    // redraws the whole screen, on every frame.
    ShaderEffectSource {
        id: shownLevelsSource

        hideSource: true
        live: false
        recursive: true
        smooth: false
        sourceItem: fadeStepEffect
        textureSize: root.cells
    }

    TextureWatch {
        source: scaledSource

        onTextureChanged: fadeClock.wake()
    }

    // Steps the cells once a frame, from a change of the picture until the
    // slower of the two fades has had time to finish.
    FrameAnimation {
        id: fadeClock

        // A step after a stall covers at most this many seconds, so a frame
        // that comes late cannot cut a fade short.
        readonly property real longestStep: 0.05
        // Seconds left before every cell has reached the picture.
        property real remaining: 0

        function wake() {
            fadeClock.remaining = Math.max(root.ledScreenFadeIn, root.ledScreenFadeOut) / 1000;
            fadeClock.start();
        }

        onTriggered: {
            const step = Math.min(fadeClock.frameTime, fadeClock.longestStep);
            fadeStepEffect.fadeStep = step;
            shownLevelsSource.scheduleUpdate();
            fadeClock.remaining -= step;
            if (fadeClock.remaining < 0) {
                fadeClock.stop();
            }
        }
    }

    ShaderEffect {
        id: ledScreenEffect

        readonly property var cellLevels: shownLevelsSource
        readonly property size faceCells: root.cells
        readonly property rect faceRect: root.pictureRect
        readonly property size itemSize: Qt.size(ledScreenEffect.width, ledScreenEffect.height)
        readonly property color ledScreenLedColor: root.ledScreenLedColor
        readonly property real ledScreenLedSize: root.pitch
        readonly property real ledScreenOffLevel: root.ledScreenOffLevel
        readonly property real ledScreenPixel: root.devicePixel
        readonly property real ledScreenRowGap: root.ledScreenRowGap
        readonly property real ledScreenStripeGap: root.ledScreenStripeGap
        readonly property real ledScreenWhiteCore: root.ledScreenWhiteCore
        readonly property real trueColour: root.trueColour ? 1 : 0

        anchors.fill: parent
        blending: true
        fragmentShader: '/shaders/kerfur.frag.qsb'
        layer.enabled: true
        layer.smooth: true
    }

    Glow {
        anchors.fill: parent
        blurMultiplier: root.blurMultiplier
        glowBlendMode: root.glowBlendMode
        glowBloom: root.glowBloom
        glowBlurAmount: root.glowBlurAmount
        // A transparent glow colour keeps the colours of the cells.
        glowColor: root.trueColour ? "transparent" : root.glowColor
        glowMaxBrightness: root.glowMaxBrightness
        source: ledScreenEffect
    }
}
