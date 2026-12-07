// Shows or sets the desktop's bit depth. Usage: mode10 list | mode10 10 [keep|login|save] | mode10 8 [keep|save]
// A change lasts until you log out; if you don't confirm within 15 seconds it goes back by itself.
// keep: no question, keep it. login: the same, but first waits until the desktop's mode has been the same for 15 seconds.
// save: no question, and macOS stores the mode in its display preferences so it is restored at the next login.
// CGDisplayMode.pixelEncoding says 8-bit for both kinds of mode, so the real depth is read from the window server's list.
import CoreGraphics
import Foundation

setvbuf(stdout, nil, _IONBF, 0)
let sky = dlopen("/System/Library/PrivateFrameworks/SkyLight.framework/SkyLight", RTLD_LAZY)
func sym<T>(_ n: String, _ t: T.Type) -> T {
    guard let p = dlsym(sky, n) else { print("this macOS has no \(n)"); exit(1) }
    return unsafeBitCast(p, to: t)
}
let cgsCount = sym("CGSGetNumberOfDisplayModes", (@convention(c) (UInt32, UnsafeMutablePointer<Int32>) -> Int32).self)
let cgsDesc = sym("CGSGetDisplayModeDescriptionOfLength", (@convention(c) (UInt32, Int32, UnsafeMutableRawPointer, Int32) -> Int32).self)
let cgsNow = sym("CGSGetCurrentDisplayMode", (@convention(c) (UInt32, UnsafeMutablePointer<Int32>) -> Int32).self)
let cgsSet = sym("CGSConfigureDisplayMode", (@convention(c) (CGDisplayConfigRef?, UInt32, Int32) -> Int32).self)

struct Mode { let index: Int32, w: UInt32, h: UInt32, row: UInt32, bits: UInt32, hz: UInt32, id: UInt32 }
func read(_ i: Int32) -> Mode? {
    let b = UnsafeMutableRawPointer.allocate(byteCount: 0xD4, alignment: 8)
    defer { b.deallocate() }
    memset(b, 0, 0xD4)
    guard cgsDesc(d, i, b, 0xD4) == 0 else { return nil }
    func u(_ o: Int) -> UInt32 { b.load(fromByteOffset: o, as: UInt32.self) }
    return Mode(index: i, w: u(8), h: u(12), row: u(20), bits: u(28), hz: u(0xbc), id: u(0xc4))
}
func current() -> Mode? { var i: Int32 = -1; return cgsNow(d, &i) == 0 ? read(i) : nil }
func line(_ m: Mode) -> String {
    let hz = String(format: "%.2f Hz", Double(m.hz >> 16) + Double(m.hz & 0xffff) / 65536)
    return "\(m.w)x\(m.h) \(hz) \(m.bits)-bit (mode \(m.index))"
}
func counter(_ n: String) -> UInt64 {
    var v: UInt64 = 0, s = 8
    return sysctlbyname("debug." + n, &v, &s, nil, 0) == 0 ? v : 0
}
func frames(_ label: String, _ secs: Double) {
    let a = counter("nvaccel_iop_ok"), b = counter("nvaccel_iop_l10r")
    Thread.sleep(forTimeInterval: secs)
    print("\(label): \(counter("nvaccel_iop_ok") - a) frames, \(counter("nvaccel_iop_l10r") - b) of them 10-bit")
}

let how = CommandLine.arguments.count > 2 ? CommandLine.arguments[2] : ""
guard ["", "keep", "login", "save"].contains(how) else { print("usage: mode10 list | 10 [keep|login|save] | 8 [keep|save]"); exit(1) }
var d = CGMainDisplayID()
if how == "login" {   // macOS walks through several modes after login; a change in the middle of that is lost
    print(Date(), "waiting for the desktop to settle")
    var last: Int32 = -1, same = 0
    for _ in 0..<180 where same < 15 {
        Thread.sleep(forTimeInterval: 1)
        d = CGMainDisplayID()
        let i = current()?.index ?? -1
        same = i >= 0 && i == last ? same + 1 : 0
        last = i
    }
    guard same >= 15 else { print("the mode did not settle, nothing changed"); exit(1) }
}
var n: Int32 = 0
guard cgsCount(d, &n) == 0, let now = current() else { print("could not read the display modes"); exit(1) }
let all = (0..<n).compactMap(read)
let arg = CommandLine.arguments.count > 1 ? CommandLine.arguments[1] : "list"
print("now:", line(now))
print("modes: \(all.count), 10-bit: \(all.filter { $0.bits == 10 }.count)")
guard ["list", "8", "10"].contains(arg) else { print("usage: mode10 list | 8 | 10"); exit(1) }
let want: UInt32 = arg == "8" ? 8 : arg == "10" ? 10 : (now.bits == 10 ? 8 : 10)
// hz is 16.16 fixed point; id is the driver's mode, the same for both depths.
let fits = all.filter { $0.bits == want && $0.w == now.w && $0.h == now.h && $0.row == now.row && $0.hz == now.hz && $0.id == now.id }
if arg == "list" { print("\(want)-bit version of this mode:", fits.map(line).joined(separator: "; "))
    for m in all where m.w == now.w && m.h == now.h { print("  ", line(m), "id", String(m.id, radix: 16)) }; exit(0) }
if now.bits == want && how != "save" { print("already \(arg)-bit"); exit(0) }
guard let target = now.bits == want ? now : fits.first else { print("no matching \(arg)-bit mode"); exit(1) }

func set(_ m: Mode) -> Int32 {
    var c: CGDisplayConfigRef?
    var e = CGBeginDisplayConfiguration(&c).rawValue
    if e != 0 { return e }
    e = cgsSet(c, d, m.index)
    if e != 0 { CGCancelDisplayConfiguration(c); return e }
    return CGCompleteDisplayConfiguration(c, how == "save" ? .permanently : .forSession).rawValue
}
signal(SIGINT, SIG_IGN); signal(SIGHUP, SIG_IGN); signal(SIGTERM, SIG_IGN)  // closing the window must not skip the way back
frames("before", 3)
let e = set(target)
Thread.sleep(forTimeInterval: 2)
let got = current()
print("set:", got.map(line) ?? "?")
guard e == 0, got?.bits == want else {
    print("macOS did not take the mode (error \(e))", got?.index == now.index ? "nothing changed" : set(now) == 0 ? "went back" : "log out to reset")
    exit(1)
}
if how != "" {
    frames("after", 5)
    print(how == "save" ? "saved: macOS restores it at login; go back with: mode10 8 save" : "kept until you log out; go back with: mode10 8")
    exit(0)
}
print("Picture OK? Press Return within 15 seconds to keep it...")
var p = pollfd(fd: 0, events: Int16(POLLIN), revents: 0)
if poll(&p, 1, 15000) > 0, p.revents & Int16(POLLIN) != 0, readLine() != nil {
    frames("after", 5)
    print("kept until you log out; go back with: mode10 8")
    exit(0)
}
let r = set(now)
Thread.sleep(forTimeInterval: 1)
print("no answer, going back:", r == 0 && current()?.bits == now.bits ? "done" : "FAILED, log out to reset")
