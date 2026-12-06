import Core
import Display
import QtQuick
import QtQuick.Window
import Tools
import qml 1.0

Window {
    id: root

    function requestExit() {
        Session.end();
    }

    // Whether a text field or the skill editor has the keyboard. Esc and Tab
    // belong to it then: Esc closes the editor instead of quitting.
    function typing() {
        return root.activeFocusItem instanceof TextInput || root.activeFocusItem instanceof TextEdit;
    }

    function toggleControls() {
        KSettings.showControls = !KSettings.showControls;
    }

    color: "black"
    visibility: Window.FullScreen
    visible: true

    Shortcut {
        enabled: KSettings.allowEscapeShortcut && !root.typing()
        sequence: "Esc"

        onActivated: root.requestExit()
    }

    Shortcut {
        enabled: !root.typing()
        sequence: "Tab"

        onActivated: root.toggleControls()
    }

    // A picture from `Images`, picked at random, in place of the face.
    Shortcut {
        enabled: !root.typing()
        sequence: "P"

        onActivated: Images.showRandom()
    }

    // Commands sent to `Remote`'s socket, each doing what its button or key
    // does.
    Connections {
        function onAngryRequested() {
            face.press(Qt.BackButton);
        }

        function onAnimRequested() {
            face.press(Qt.ForwardButton);
        }

        function onGreetRequested() {
            face.press(Qt.MiddleButton);
        }

        function onImageRequested() {
            Images.showRandom();
        }

        function onMeowRequested() {
            face.press(Qt.LeftButton);
        }

        function onWinkRequested(seconds) {
            face.winkFor(seconds);
        }

        target: Remote
    }

    Face {
        id: face

        anchors.fill: parent
        visible: true

        onHeld: root.toggleControls()
    }

    ControlPanel {
        id: controlPanel

        anchors.right: parent.right
        anchors.top: parent.top
        faceTracker: face.faceTracker
        holdToToggleMs: face.holdDuration
        speechRecognizer: face.speechRecognizer
        height: Window.height
        // A share of a wide screen, and as much as the controls need on a
        // narrow one.
        width: Math.min(Window.width, Math.max(0.15 * Window.width, controlPanel.minimumWidth))
    }
}
