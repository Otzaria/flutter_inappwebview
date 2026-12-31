import AppKit

/// Decides what happens to a key event of a web view hosted inside another UI toolkit.
///
/// WebKit gives the page the first chance at a key and re-sends the same NSEvent when the
/// page leaves it unused; it then travels up the responder chain to the host. Flutter sends
/// what it does not use back to the window, which offers it to the web view again, and the
/// page would receive the same key forever. Main thread only.
final class HostedKeyEventRouter {
    // Several keys can be awaiting WebKit or Flutter at once. Track the original
    // objects independently and let AppKit release them normally.
    private let events = NSMapTable<NSEvent, NSNumber>(
        keyOptions: [.weakMemory, .objectPointerPersonality], valueOptions: .strongMemory
    )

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
        let wasOffered = events.object(forKey: event) != nil
        events.setObject(NSNumber(value: wasOffered), forKey: event)
    }

    /// `webKit` is `super.performKeyEquivalent`.
    func performKeyEquivalent(with event: NSEvent, isFirstResponder: Bool,
                              webKit: (NSEvent) -> Bool) -> Bool {
        // Back from the host: handing it to WebKit would start the loop again.
        if events.object(forKey: event)?.boolValue == true {
            return false
        }
        guard isFirstResponder else {
            return webKit(event)
        }
        events.setObject(NSNumber(value: false), forKey: event)
        if webKit(event) {
            return true
        }
        return Self.editMenu.performKeyEquivalent(with: event)
    }
}
