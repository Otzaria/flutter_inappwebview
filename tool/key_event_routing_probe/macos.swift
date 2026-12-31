// Drives a real WKWebView with native key events inside a host that routes keys like
// Flutter's engine: an unused key is handed, asynchronously, back to the window.
import AppKit
import WebKit

final class ProductionWebView: WKWebView {
    private let keyEventRouter = HostedKeyEventRouter()

__GLUE__
}

final class HostView: NSView {
    var received: [UInt16] = []

    override func keyDown(with event: NSEvent) {
        received.append(event.keyCode)
        // Enough to tell a loop from a single delivery, without spinning forever.
        if received.count < 20 {
            DispatchQueue.main.async { self.window?.keyDown(with: event) }
        }
    }
}

final class OtherView: NSView {
    override var acceptsFirstResponder: Bool { true }
}

final class MenuSpy: NSObject {
    var fired = 0
    @objc func fire(_ sender: Any?) { fired += 1 }
}

struct Key {
    let code: UInt16
    let characters: String
    let ignoringModifiers: String
    let modifiers: NSEvent.ModifierFlags

    init(_ code: UInt16, _ characters: String, _ modifiers: NSEvent.ModifierFlags = [],
         ignoringModifiers: String? = nil) {
        self.code = code
        self.characters = characters
        self.ignoringModifiers = ignoringModifiers ?? characters
        self.modifiers = modifiers
    }
}

let html = """
<meta charset=utf-8>
<textarea id=t>abcdef</textarea><p id=p>static text</p>
<script>
window.keys = 0;
window.cancel = false;
addEventListener('keydown', e => {
  if (e.key === 'Meta' || e.key === 'Shift' || e.key === 'Control') return;
  window.keys++;
  if (window.cancel) e.preventDefault();
}, true);
</script>
"""

@MainActor
final class Probe {
    let window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 600, height: 400),
                          styleMask: [.titled], backing: .buffered, defer: false)
    let host = HostView(frame: NSRect(x: 0, y: 0, width: 600, height: 400))
    let other = OtherView(frame: NSRect(x: 0, y: 0, width: 1, height: 1))
    let spy = MenuSpy()
    var web: WKWebView!
    var failures: [String] = []

    func run() async {
        window.contentView = host
        host.addSubview(other)
        await activateWindow()
        check(window.isKeyWindow && NSApp.isActive, "the probe window is key")
        guard window.isKeyWindow && NSApp.isActive else { return }

        // The host's own menu item, like a Flutter PlatformMenuItem with a shortcut.
        let item = NSMenuItem(title: "Host copy", action: #selector(MenuSpy.fire(_:)),
                              keyEquivalent: "c")
        item.target = spy
        let submenu = NSMenu()
        submenu.addItem(item)
        let top = NSMenuItem()
        top.submenu = submenu
        NSApp.mainMenu = NSMenu()
        NSApp.mainMenu!.addItem(top)

        // Control: without the override, an unused key never stops coming back.
        await load(WKWebView(frame: host.bounds))
        await press(Key(38, "j"), on: "document.activeElement.blur()")
        check(host.received.count >= 5, "a plain WKWebView reproduces the loop", host.received.count)

        await load(ProductionWebView(frame: host.bounds))
        for (name, key) in [("letter", Key(38, "j")), ("space", Key(49, " ")),
                            ("Control-K", Key(40, "\u{0B}", .control, ignoringModifiers: "k")),
                            ("Command-L", Key(37, "l", .command))] {
            await press(key, on: "document.activeElement.blur()")
            let pageKeys = await number("window.keys")
            check(pageKeys == 1 && host.received.count == 1,
                  "\(name): the page and the host get it once", "page=\(pageKeys) host=\(host.received.count)")
        }

        // Interleave two deliveries before the host returns either one.
        let router = HostedKeyEventRouter()
        let first = event(.keyDown, Key(38, "j"))
        let second = event(.keyDown, Key(49, " "))
        router.willHandleKeyDown(first)
        router.willHandleKeyDown(second)
        router.willHandleKeyDown(first)
        router.willHandleKeyDown(second)
        for keyEvent in [first, second] {
            let offeredAgain = router.performKeyEquivalent(with: keyEvent, isFirstResponder: true) { _ in true }
            check(!offeredAgain, "an interleaved key returned by the host skips WebKit")
        }

        let select = "t.focus(); t.value = 'abcdef'; t.setSelectionRange(0, 3)"
        await editCommand(Key(8, "c", .command), select, clipboard: "abc", value: "abcdef", "Command-C")
        await editCommand(Key(7, "x", .command), select, clipboard: "abc", value: "def", "Command-X")
        await editCommand(Key(9, "v", .command), select, clipboard: "old", value: "olddef", "Command-V")
        await editCommand(Key(9, "V", [.command, .option, .shift]), select,
                          clipboard: "old", value: "olddef", "Option-Shift-Command-V")
        // Hebrew layout: Command switches the characters to Latin, the other property stays.
        await editCommand(Key(8, "c", .command, ignoringModifiers: "\u{05D1}"), select,
                          clipboard: "abc", value: "abcdef", "Command-C on a Hebrew layout")
        await editCommand(Key(8, "c", .command),
                          "document.activeElement.blur(); getSelection().selectAllChildren(p)",
                          clipboard: "static text", value: "abcdef", "Command-C on page text",
                          resetValue: true)

        await press(Key(0, "a", .command), on: "t.focus(); t.value = 'abcdef'; t.setSelectionRange(6, 6)")
        let selected = await number("t.selectionEnd - t.selectionStart")
        check(selected == 6, "Command-A selects all", selected)

        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString("XY", forType: .string)
        await press(Key(9, "v", .command), on: "t.focus(); t.value = 'abc'; t.setSelectionRange(3, 3)")
        await press(Key(6, "z", .command), on: "0")
        let undone = await string("t.value")
        check(undone == "abc", "Command-Z undoes the paste", undone)
        await press(Key(6, "Z", [.command, .shift]), on: "0")
        let redone = await string("t.value")
        check(redone == "abcXY", "Shift-Command-Z redoes it", redone)

        check(spy.fired == 0, "the focused web view takes the edit keys before the menu", spy.fired)

        _ = await evaluate("window.cancel = true")
        await editCommand(Key(8, "c", .command), select, clipboard: "old", value: "abcdef",
                          "preventDefault() keeps the key with the page")
        check(host.received.isEmpty, "a key the page took does not reach the host", host.received.count)
        _ = await evaluate("window.cancel = false")

        await activateWindow()
        window.makeFirstResponder(other)
        setClipboard("old")
        host.received = []
        post(Key(8, "c", .command))
        await wait(0.5)
        check(clipboard() == "old", "an unfocused web view leaves the key alone", clipboard())
        check(spy.fired == 1, "an unfocused web view lets the menu have it", spy.fired)
    }

    func editCommand(_ key: Key, _ setup: String, clipboard expected: String, value: String,
                     _ name: String, resetValue: Bool = false) async {
        if resetValue { _ = await evaluate("t.value = 'abcdef'") }
        setClipboard("old")
        await press(key, on: setup)
        let value_ = await string("t.value")
        check(clipboard() == expected && value_ == value, name,
              "clipboard=\(clipboard()) value=\(value_)")
    }

    func load(_ view: WKWebView) async {
        web?.removeFromSuperview()
        web = view
        host.addSubview(view)
        view.loadHTMLString(html, baseURL: nil)
        for _ in 0..<100 {
            await wait(0.05)
            if await number("typeof window.keys === 'number' ? 1 : 0") == 1 { break }
        }
    }

    func activateWindow() async {
        if window.isKeyWindow && NSApp.isActive { return }
        NSApp.activate(ignoringOtherApps: true)
        window.makeKeyAndOrderFront(nil)
        for _ in 0..<40 {
            if window.isKeyWindow && NSApp.isActive { return }
            await wait(0.1)
        }
    }

    func press(_ key: Key, on setup: String) async {
        await activateWindow()
        window.makeFirstResponder(web)
        _ = await evaluate(setup + "; window.keys = 0")
        await wait(0.1)
        host.received = []
        post(key)
        await wait(0.6)
        if !window.isKeyWindow || !NSApp.isActive {
            check(false, "the probe lost keyboard focus during \(key.characters)")
        }
    }

    func post(_ key: Key) {
        for type in [NSEvent.EventType.keyDown, .keyUp] {
            NSApp.postEvent(event(type, key), atStart: false)
        }
    }

    func event(_ type: NSEvent.EventType, _ key: Key) -> NSEvent {
        NSEvent.keyEvent(
            with: type, location: .zero, modifierFlags: key.modifiers,
            timestamp: ProcessInfo.processInfo.systemUptime,
            windowNumber: window.windowNumber, context: nil, characters: key.characters,
            charactersIgnoringModifiers: key.ignoringModifiers, isARepeat: false,
            keyCode: key.code)!
    }

    func setClipboard(_ text: String) {
        NSPasteboard.general.clearContents()
        NSPasteboard.general.setString(text, forType: .string)
    }

    func clipboard() -> String { NSPasteboard.general.string(forType: .string) ?? "" }

    func evaluate(_ script: String) async -> String {
        await withCheckedContinuation { done in
            web.evaluateJavaScript("String(eval(\(quoted(script))))") { value, _ in
                done.resume(returning: value as? String ?? "")
            }
        }
    }

    func quoted(_ text: String) -> String {
        let data = try! JSONSerialization.data(withJSONObject: [text])
        return String(String(data: data, encoding: .utf8)!.dropFirst().dropLast())
    }

    func string(_ script: String) async -> String { await evaluate(script) }

    func number(_ script: String) async -> Int { Int(await evaluate(script)) ?? -1 }

    func wait(_ seconds: Double) async {
        try? await Task.sleep(nanoseconds: UInt64(seconds * 1_000_000_000))
    }

    func check(_ passed: Bool, _ name: String, _ detail: Any = "") {
        print("\(passed ? "PASS" : "FAIL") \(name)\(passed ? "" : " (\(detail))")")
        if !passed { failures.append(name) }
    }
}

final class ProbeApplication: NSObject, NSApplicationDelegate {
    func applicationDidFinishLaunching(_ notification: Notification) {
        Task { @MainActor in
            let pasteboard = NSPasteboard.general
            let saved = (pasteboard.pasteboardItems ?? []).map { item in
                let copy = NSPasteboardItem()
                for type in item.types {
                    if let data = item.data(forType: type) {
                        copy.setData(data, forType: type)
                    }
                }
                return copy
            }.filter { !$0.types.isEmpty }
            let probe = Probe()
            await probe.run()
            pasteboard.clearContents()
            if !saved.isEmpty { pasteboard.writeObjects(saved) }
            let passed = probe.failures.isEmpty
            if passed { print("Key event routing probe passed") }
            fflush(stdout)
            exit(passed ? 0 : 1)
        }
    }
}

@main
struct Main {
    @MainActor static func main() {
        let app = NSApplication.shared
        app.setActivationPolicy(.regular)
        let delegate = ProbeApplication()
        app.delegate = delegate
        app.run()
    }
}
