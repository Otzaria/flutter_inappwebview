import AppKit

/// Decides what happens to a key event of a web view hosted inside another UI toolkit.
///
/// WebKit gives the page the first chance at a key and re-sends the same NSEvent when the
/// page leaves it unused; it then travels up the responder chain to the host. Flutter sends
/// what it does not use back to the window, which offers it to the web view again, and the
/// page would receive the same key forever. Main thread only.
final class HostedKeyEventRouter {
    private var offered: NSEvent?
    private var returned: NSEvent?

    /// The Edit commands a macOS app gets from its menu. A host menu bar may not have them
    /// (Flutter's `PlatformMenuBar` cannot), and then WebKit never copies or pastes.
    private static let editMenu: NSMenu = {
        let menu = NSMenu()
        menu.autoenablesItems = false
        func add(_ action: String, _ key: String, _ modifiers: NSEvent.ModifierFlags = .command) {
            let item = menu.addItem(withTitle: action, action: Selector(action), keyEquivalent: key)
            item.keyEquivalentModifierMask = modifiers
        }
        add("cut:", "x")
        add("copy:", "c")
        add("paste:", "v")
        add("pasteAsPlainText:", "V", [.command, .option])
        add("selectAll:", "a")
        add("undo:", "z")
        add("redo:", "Z")
        return menu
    }()

    /// Call from `keyDown`: the second delivery of an event is the one the page left unused.
    func willHandleKeyDown(_ event: NSEvent) {
        if event === offered {
            returned = event
        } else {
            offered = event
        }
    }

    /// `webKit` is `super.performKeyEquivalent`.
    func performKeyEquivalent(with event: NSEvent, isFirstResponder: Bool,
                              webKit: (NSEvent) -> Bool) -> Bool {
        guard isFirstResponder else {
            return webKit(event)
        }
        // Back from the host: handing it to WebKit would start the loop again.
        if event === returned {
            return false
        }
        offered = event
        return webKit(event) || Self.editMenu.performKeyEquivalent(with: event)
    }
}
