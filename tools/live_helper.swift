// tools/live_helper.swift: what tools/live_check.sh needs from macOS and zsh cannot ask for. Built by it into its own run folder. It asks for no permission and changes no setting but the sound output (sound set).
//   ready                       exit 0: keys may be posted and input be watched without a question, and the screen is not locked. Says what is missing
//   idle                        seconds since the last keyboard, mouse or trackpad input
//   now                         the clock the picture log counts in
//   games                       every open app that is a game, "pid path" a line
//   state <pid>                 front= min= full= shown= over=   (in front, minimized, full screen, a window of it on this Space, a system question above everything)
//   key <pid> <cmd-m|cmd-q|ctrl-cmd-f|esc>   to that process alone, and only while it is in front
//   dock <pid>                  presses that very app's icon in the Dock (through Accessibility: no pointer moves)
//   icons                       how many apps the Dock shows (only reads)
//   unminimize <pid>            its window back without the Dock, after the Dock failed
//   sound get | other | set <uid> | where <pid> | volume <uid>   (0 to 1; only read)
//   watch <pid> <run folder>    a process of its own, until <run>/undo/done says that <pid> has put everything right. It writes the reason into <run>/input and sends <pid> TERM: at the first real input, or when
//                               the game has been heard for LOUD seconds (since the time in <run>/undo/loud). When <pid> does not come to an end after that, it is ended by force;
//                               when it is gone without "done", LIVE_CLEAN makes its clean-up
//   selftest                    whether real and own input are told apart; nothing is posted
// Every process named to key, dock and unminimize has to run from LIVE_ROOT, so nothing here can reach another app or the copy the player plays.
import AppKit
import ApplicationServices
import CoreAudio

let mark: Int64 = 0x534D_4C49_5645  // on every event made here
func say(_ s: String) { print(s); fflush(stdout) }
func stop(_ s: String, _ code: Int32 = 1) -> Never { FileHandle.standardError.write((s + "\n").data(using: .utf8)!); exit(code) }
let args = CommandLine.arguments
func arg(_ i: Int) -> String { args.count > i ? args[i] : "" }

// MARK: the game
func ours(_ s: String) -> NSRunningApplication {
    guard let pid = pid_t(s), let app = NSRunningApplication(processIdentifier: pid), let at = app.bundleURL?.resolvingSymlinksInPath().path else { stop("no such app: \(s)") }
    guard let root = ProcessInfo.processInfo.environment["LIVE_ROOT"], !root.isEmpty, at.hasPrefix(root + "/") else { stop("REFUSED: \(at) is not a test copy") }
    return app
}
func inFront(_ app: NSRunningApplication) -> Bool { NSWorkspace.shared.frontmostApplication?.processIdentifier == app.processIdentifier }
func value(_ e: AXUIElement, _ name: String) -> AnyObject? { var v: AnyObject?; return AXUIElementCopyAttributeValue(e, name as CFString, &v) == .success ? v : nil }
func windows(_ app: NSRunningApplication) -> [AXUIElement] {
    let e = AXUIElementCreateApplication(app.processIdentifier); AXUIElementSetMessagingTimeout(e, 2)
    var all = value(e, kAXWindowsAttribute) as? [AXUIElement] ?? []
    if all.isEmpty, let w = value(e, kAXMainWindowAttribute) { all = [w as! AXUIElement] }
    return all
}
func dockIcons() -> [AXUIElement] {
    guard let d = NSRunningApplication.runningApplications(withBundleIdentifier: "com.apple.dock").first else { stop("there is no Dock") }
    let dock = AXUIElementCreateApplication(d.processIdentifier); AXUIElementSetMessagingTimeout(dock, 2)
    return (value(dock, kAXChildrenAttribute) as? [AXUIElement] ?? []).flatMap { value($0, kAXChildrenAttribute) as? [AXUIElement] ?? [] }
}
func iconPath(_ e: AXUIElement) -> String? { (value(e, kAXURLAttribute) as? URL)?.resolvingSymlinksInPath().path }
func onScreen() -> [[String: Any]] { CGWindowListCopyWindowInfo([.optionOnScreenOnly], kCGNullWindowID) as? [[String: Any]] ?? [] }
func size(_ w: [String: Any]) -> Double { let b = w["kCGWindowBounds"] as? [String: Double] ?? [:]; return (b["Width"] ?? 0) * (b["Height"] ?? 0) }

// MARK: keys
func press(_ key: CGKeyCode, _ flags: CGEventFlags, to send: (CGEvent) -> Void) {
    let source = CGEventSource(stateID: .privateState); source?.userData = mark
    for down in [true, false] {
        guard let e = CGEvent(keyboardEventSource: source, virtualKey: key, keyDown: down) else { stop("no event could be made") }
        e.flags = flags; e.setIntegerValueField(.eventSourceUserData, value: mark); send(e); usleep(40_000)
    }
}

// MARK: input. The keys sent here go to the game alone and never come by; they carry a mark all the same. Everything else counts as real, also what another program made: someone may be working from afar
let kinds: [UInt32: String] = [1: "mouse button", 2: "mouse button", 3: "mouse button", 4: "mouse button", 5: "pointer", 6: "pointer", 7: "pointer", 10: "key", 11: "key", 12: "key", 14: "media key", 22: "scrolling", 25: "mouse button", 26: "mouse button", 27: "pointer", 29: "trackpad"]
func real(_ type: UInt32, _ e: CGEvent) -> Bool {
    if e.getIntegerValueField(.eventSourceUserData) == mark || kinds[type] == nil { return false }
    if type == 5 { return e.getIntegerValueField(.mouseEventDeltaX) != 0 || e.getIntegerValueField(.mouseEventDeltaY) != 0 }  // macOS sends an empty one when windows move under a still pointer
    if type == 14 { return NSEvent(cgEvent: e)?.subtype.rawValue == 8 }  // the others of this kind are macOS's own notes
    return true
}
let LOUD = 240.0, GRACE = 75.0, GRACE_LOUD = 30.0   // seconds. Heard for at most 4 min + 30 s + the clean-up's 10 s
var tellPid: pid_t = 0, run = "", tap: CFMachPort?, told: Date?, gone = false
func filled(_ name: String) -> String? { let t = try? String(contentsOfFile: run + "/" + name, encoding: .utf8).trimmingCharacters(in: .whitespacesAndNewlines); return t?.isEmpty == false ? t : nil }
func tell(_ reason: String) {
    guard told == nil, !gone else { return }
    told = Date(); try? (reason + "\n").write(toFile: run + "/input", atomically: true, encoding: .utf8); kill(tellPid, SIGTERM)
}

// MARK: sound
func address(_ what: AudioObjectPropertySelector, _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> AudioObjectPropertyAddress { .init(mSelector: what, mScope: scope, mElement: kAudioObjectPropertyElementMain) }
let system = AudioObjectID(kAudioObjectSystemObject)
func ids(_ o: AudioObjectID, _ what: AudioObjectPropertySelector, _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> [AudioObjectID] {
    var a = address(what, scope), n: UInt32 = 0; guard AudioObjectGetPropertyDataSize(o, &a, 0, nil, &n) == 0, n > 0 else { return [] }
    var out = [AudioObjectID](repeating: 0, count: Int(n) / 4); return AudioObjectGetPropertyData(o, &a, 0, nil, &n, &out) == 0 ? out : []
}
func number(_ o: AudioObjectID, _ what: AudioObjectPropertySelector) -> UInt32 { var a = address(what), v: UInt32 = 0, n: UInt32 = 4; return AudioObjectGetPropertyData(o, &a, 0, nil, &n, &v) == 0 ? v : 0 }
func text(_ o: AudioObjectID, _ what: AudioObjectPropertySelector) -> String {
    var a = address(what), v: Unmanaged<CFString>?, n = UInt32(MemoryLayout<CFString?>.size); return AudioObjectGetPropertyData(o, &a, 0, nil, &n, &v) == 0 ? (v?.takeRetainedValue() as String? ?? "") : ""
}
func uid(_ d: AudioObjectID) -> String { text(d, kAudioDevicePropertyDeviceUID) }
func described(_ d: AudioObjectID) -> String { uid(d) + "\t" + text(d, kAudioObjectPropertyName) }

switch arg(1) {
case "ready":
    let session = CGSessionCopyCurrentDictionary() as? [String: Any] ?? [:]
    let bad = [AXIsProcessTrusted() ? "" : "Accessibility is not allowed for this app", CGPreflightPostEventAccess() ? "" : "posting keys is not allowed", CGPreflightListenEventAccess() ? "" : "watching input is not allowed",
               session["kCGSSessionOnConsoleKey"] as? Bool == true ? "" : "another user has the screen", session["CGSSessionScreenIsLocked"] as? Bool == true ? "the screen is locked" : ""].filter { !$0.isEmpty }
    if bad.isEmpty { say("keys, input and Accessibility are allowed; the screen is not locked") } else { stop(bad.joined(separator: "; ")) }
case "idle":
    let any = CGEventType(rawValue: ~0)!; say(String(Int(min(CGEventSource.secondsSinceLastEventType(.hidSystemState, eventType: any), CGEventSource.secondsSinceLastEventType(.combinedSessionState, eventType: any)))))
case "now": say(String(format: "%.3f", CACurrentMediaTime()))
case "games":
    for a in NSWorkspace.shared.runningApplications {
        guard let u = a.bundleURL else { continue }
        let kind = Bundle(url: u)?.object(forInfoDictionaryKey: "LSApplicationCategoryType") as? String ?? ""
        if kind.hasSuffix("games") || u.path.contains("/Desktop/Games/") { say("\(a.processIdentifier) \(u.path)") }
    }
case "state":
    let a = ours(arg(2)), w = windows(a), list = onScreen()
    let min = w.contains { value($0, kAXMinimizedAttribute) as? Bool == true }, full = w.contains { value($0, "AXFullScreen") as? Bool == true }
    let shown = list.contains { ($0["kCGWindowOwnerPID"] as? pid_t) == a.processIdentifier && size($0) > 100_000 }
    let over = Set(list.filter { ["UserNotificationCenter", "SecurityAgent", "CoreServicesUIAgent", "universalAccessAuthWarn"].contains($0["kCGWindowOwnerName"] as? String ?? "") && size($0) > 10_000 }.map { $0["kCGWindowOwnerName"] as! String })
    say("front=\(inFront(a) ? 1 : 0) min=\(min ? 1 : 0) full=\(full ? 1 : 0) shown=\(shown ? 1 : 0) over=\(over.sorted().joined(separator: ","))")
case "key":
    let a = ours(arg(2)), all: [String: (CGKeyCode, CGEventFlags)] = ["cmd-m": (46, .maskCommand), "cmd-q": (12, .maskCommand), "ctrl-cmd-f": (3, [.maskControl, .maskCommand]), "esc": (53, [])]
    guard let k = all[arg(3)] else { stop("no such key", 2) }
    guard inFront(a) else { stop("not in front, nothing sent", 3) }
    press(k.0, k.1) { $0.postToPid(a.processIdentifier) }
case "dock":
    let a = ours(arg(2)), at = a.bundleURL!.resolvingSymlinksInPath().path
    guard let icon = dockIcons().first(where: { iconPath($0) == at }) else { stop("its icon is not in the Dock") }
    guard AXUIElementPerformAction(icon, kAXPressAction as CFString) == .success else { stop("the Dock did not take the press") }
case "icons":
    let n = dockIcons().filter { iconPath($0) != nil }.count; if n == 0 { stop("the Dock shows no app") }; say("\(n) apps in the Dock")
case "unminimize":
    let a = ours(arg(2)); for w in windows(a) { AXUIElementSetAttributeValue(w, kAXMinimizedAttribute as CFString, kCFBooleanFalse) }; a.activate()
case "sound":
    let now = AudioObjectID(number(system, kAudioHardwarePropertyDefaultOutputDevice))
    let plain: [UInt32] = [kAudioDeviceTransportTypeBuiltIn, kAudioDeviceTransportTypeHDMI, kAudioDeviceTransportTypeDisplayPort, kAudioDeviceTransportTypeUSB]
    let out = ids(system, kAudioHardwarePropertyDevices).filter { !ids($0, kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput).isEmpty && number($0, kAudioDevicePropertyDeviceIsAlive) == 1 }
    switch arg(2) {
    case "get": say(described(now))
    case "other":   // only a plain one: a phone, a pair of earphones or AirPlay would connect or play elsewhere
        guard let d = out.filter({ $0 != now }).compactMap({ d in plain.firstIndex(of: number(d, kAudioDevicePropertyTransportType)).map { ($0, d) } }).min(by: { $0.0 < $1.0 })?.1 else { stop("there is no second sound output") }
        say(described(d))
    case "set":
        guard var d = out.first(where: { uid($0) == arg(3) }) else { stop("that sound output is not there") }
        var a = address(kAudioHardwarePropertyDefaultOutputDevice); let r = AudioObjectSetPropertyData(system, &a, 0, nil, 4, &d); usleep(300_000)
        guard r == 0, AudioObjectID(number(system, kAudioHardwarePropertyDefaultOutputDevice)) == d else { stop("macOS did not switch the sound output (\(r))") }
    case "where":
        let pid = ours(arg(3)).processIdentifier
        for p in ids(system, kAudioHardwarePropertyProcessObjectList) where pid_t(bitPattern: number(p, kAudioProcessPropertyPID)) == pid && number(p, kAudioProcessPropertyIsRunningOutput) == 1 {
            for d in ids(p, kAudioProcessPropertyDevices, kAudioObjectPropertyScopeOutput) { say(described(d)) }
        }
    case "volume":
        guard let d = out.first(where: { uid($0) == arg(3) }) else { stop("that sound output is not there") }
        let found = [0, 1, 2].compactMap { (e: UInt32) -> Float32? in
            var a = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyVolumeScalar, mScope: kAudioObjectPropertyScopeOutput, mElement: e), v: Float32 = 0, n: UInt32 = 4
            return AudioObjectHasProperty(d, &a) && AudioObjectGetPropertyData(d, &a, 0, nil, &n, &v) == 0 ? v : nil
        }
        guard let v = found.max() else { stop("its volume cannot be read") }; say(String(format: "%.2f", v))
    default: stop("sound get | other | set <uid> | where <pid> | volume <uid>", 2)
    }
case "watch":
    setsid(); tellPid = pid_t(arg(2)) ?? 0; run = arg(3); guard tellPid > 1, kill(tellPid, 0) == 0 else { stop("whom to tell?", 2) }
    let end = DispatchSource.makeProcessSource(identifier: tellPid, eventMask: .exit, queue: .main); end.setEventHandler { gone = true }; end.resume()   // (told by macOS: until then the number is still that process)
    let mask = kinds.keys.reduce(CGEventMask(0)) { $0 | (1 << CGEventMask($1)) }
    tap = CGEvent.tapCreate(tap: .cgSessionEventTap, place: .headInsertEventTap, options: .listenOnly, eventsOfInterest: mask, callback: { _, type, e, _ in
        if type == .tapDisabledByTimeout || type == .tapDisabledByUserInput { if let t = tap { CGEvent.tapEnable(tap: t, enable: true) } }
        else if real(type.rawValue, e) {   // the kind only: what was typed is nobody's business
            tell("real input: \(kinds[type.rawValue] ?? "?") at \(Date())")
        }
        return nil
    }, userInfo: nil)
    guard let t = tap else { stop("input cannot be watched", 3) }
    CFRunLoopAddSource(CFRunLoopGetMain(), CFMachPortCreateRunLoopSource(nil, t, 0), .commonModes); CGEvent.tapEnable(tap: t, enable: true); say("watching")
    Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in
        if filled("undo/done") != nil { exit(0) }
        if gone {   // cut off without a word
            if let c = ProcessInfo.processInfo.environment["LIVE_CLEAN"] { let p = Process(); p.executableURL = URL(fileURLWithPath: c); p.arguments = ["--clean", run]; try? p.run(); p.waitUntilExit() }
            exit(0)
        }
        let loud = filled("undo/loud").flatMap { Double($0) }
        if let since = loud, Date().timeIntervalSince1970 - since > LOUD { tell("the sound had been on for \(Int(LOUD)) s") }
        if let t = told, Date().timeIntervalSince(t) > (loud != nil ? GRACE_LOUD : GRACE) { kill(tellPid, SIGKILL) }
    }
    CFRunLoopRun()
case "selftest":
    var bad = 0; func check(_ ok: Bool, _ what: String) { say("\(ok ? "ok  " : "BAD ") \(what)"); if !ok { bad += 1 } }
    let mine = CGEvent(keyboardEventSource: nil, virtualKey: 124, keyDown: true)!; mine.setIntegerValueField(.eventSourceUserData, value: mark)
    let key = CGEvent(keyboardEventSource: nil, virtualKey: 0, keyDown: true)!, move = CGEvent(mouseEventSource: nil, mouseType: .mouseMoved, mouseCursorPosition: .zero, mouseButton: .left)!
    let still = CGEvent(mouseEventSource: nil, mouseType: .mouseMoved, mouseCursorPosition: .zero, mouseButton: .left)!, wheel = CGEvent(scrollWheelEvent2Source: nil, units: .line, wheelCount: 1, wheel1: 1, wheel2: 0, wheel3: 0)!
    move.setIntegerValueField(.mouseEventDeltaX, value: 1); still.setIntegerValueField(.mouseEventDeltaX, value: 0); still.setIntegerValueField(.mouseEventDeltaY, value: 0)
    check(!real(10, mine), "a key of this script does not stop it"); check(real(10, key), "a key without its mark does"); check(real(5, move), "a moved pointer does")
    check(!real(5, still), "an empty pointer event does not"); check(real(22, wheel), "scrolling does"); check(real(1, CGEvent(mouseEventSource: nil, mouseType: .leftMouseDown, mouseCursorPosition: .zero, mouseButton: .left)!), "a click does")
    exit(bad == 0 ? 0 : 1)
default: stop("see the top of tools/live_helper.swift", 2)
}
