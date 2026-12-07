// SPDX-License-Identifier: GPL-3.0-only
// Bluetooth MIDI rig tool (#594 spike, #1767; macOS only, not run in CI): find the FM-1 advertising the BLE-MIDI service
// and talk BLE-MIDI to it from the Mac with CoreBluetooth alone (no pairing UI, no Audio MIDI Setup), so a run needs
// nobody at the Mac.
//   swift tools/ble_midi_probe.swift scan [SECONDS]          every advertiser of the BLE-MIDI service (and any "Matryoshka")
//   swift tools/ble_midi_probe.swift run [SECONDS] [BPM]     connect, subscribe, send notes and clock, log what comes back
//   swift tools/ble_midi_probe.swift listen [SECONDS]        connect, subscribe, send nothing, log what comes (the FM-1's out)
// `run` prints one JSON line per event to stdout ("ev": adv / conn / sub / rx / tx / coremidi / done) and a summary; the
// receive side keeps each BLE-MIDI message with the Mac's arrival time (mach_absolute_time, us) and the packet's 13-bit
// timestamp, so clock jitter can be measured both ways (the FM-1 logs its clock arrivals: `m1_link.py midilog`; its
// link and spacing: `m1_link.py ble`, DIAG 215). A low timestamp part smaller than the one before it in the same packet
// means the high part went up one (BLE-MIDI 1.0); before #1767 this tool missed that and read such messages 128 ms early.
import CoreBluetooth
import CoreMIDI
import Foundation

let midiService = CBUUID(string: "03B80E5A-EDE8-4B33-A751-6CE34EC4C700")
let midiIO = CBUUID(string: "7772E5DB-3868-4112-A1A9-F2669D106BF3")
var tb = mach_timebase_info_data_t()
mach_timebase_info(&tb)
func nowUs() -> Double { Double(mach_absolute_time()) * Double(tb.numer) / Double(tb.denom) / 1000.0 }
let t0 = nowUs()
func emit(_ d: [String: Any]) {
    var o = d
    o["t_us"] = Int(nowUs() - t0)
    if let j = try? JSONSerialization.data(withJSONObject: o), let s = String(data: j, encoding: .utf8) { print(s) }
    fflush(stdout)
}

func coreMidiDevices() -> [String] {
    var names: [String] = []
    for i in 0..<MIDIGetNumberOfDevices() {
        let d = MIDIGetDevice(i)
        var n: Unmanaged<CFString>?
        var off: Int32 = 0
        MIDIObjectGetIntegerProperty(d, kMIDIPropertyOffline, &off)
        if MIDIObjectGetStringProperty(d, kMIDIPropertyName, &n) == noErr, let s = n?.takeRetainedValue() {
            names.append("\(s)\(off != 0 ? " (offline)" : "")")
        }
    }
    return names
}

final class Probe: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
    let mode: String, seconds: Double, bpm: Double
    var cm: CBCentralManager!
    var target: CBPeripheral?
    var io: CBCharacteristic?
    var rxClock: [Double] = []          // Mac arrival of each F8, us
    var rxClockTs: [Int] = []           // its BLE-MIDI timestamp, ms (13 bits)
    var rxNotes: [String] = []
    var txClock = 0, txNotes = 0
    var txClockAt: [Double] = []        // when each F8 was stamped and sent, us
    var seen: [UUID: String] = [:]
    var anySeen = Set<UUID>()           // every advertiser heard (proves the Bluetooth permission)
    init(mode: String, seconds: Double, bpm: Double) {
        self.mode = mode; self.seconds = seconds; self.bpm = bpm
        super.init()
        cm = CBCentralManager(delegate: self, queue: DispatchQueue(label: "ble"))
    }
    func centralManagerDidUpdateState(_ c: CBCentralManager) {
        emit(["ev": "state", "state": c.state.rawValue, "auth": CBManager.authorization.rawValue])
        guard c.state == .poweredOn else { return }
        c.scanForPeripherals(withServices: nil, options: [CBCentralManagerScanOptionAllowDuplicatesKey: false])
        DispatchQueue.main.asyncAfter(deadline: .now() + (mode == "scan" ? seconds : 20)) {
            if self.mode == "scan" || self.target == nil { self.finish("scan over") }
        }
    }
    func centralManager(_ c: CBCentralManager, didDiscover p: CBPeripheral, advertisementData a: [String: Any], rssi: NSNumber) {
        anySeen.insert(p.identifier)
        let name = (a[CBAdvertisementDataLocalNameKey] as? String) ?? p.name ?? ""
        let uuids = (a[CBAdvertisementDataServiceUUIDsKey] as? [CBUUID]) ?? []
        let midi = uuids.contains(midiService)
        guard midi || name.lowercased().contains("matryoshka") else { return }
        if seen[p.identifier] == nil || seen[p.identifier] != name {
            seen[p.identifier] = name
            emit(["ev": "adv", "name": name, "id": p.identifier.uuidString, "rssi": rssi.intValue, "midi_service": midi,
                  "connectable": (a[CBAdvertisementDataIsConnectable] as? NSNumber)?.boolValue ?? false])
        }
        if mode != "scan", target == nil, midi, name.lowercased().contains("matryoshka") {
            target = p
            c.stopScan()
            p.delegate = self
            c.connect(p, options: nil)
            emit(["ev": "connecting", "name": name])
        }
    }
    func centralManager(_ c: CBCentralManager, didConnect p: CBPeripheral) {
        emit(["ev": "conn", "ok": true, "coremidi": coreMidiDevices()])
        p.discoverServices([midiService])
    }
    func centralManager(_ c: CBCentralManager, didFailToConnect p: CBPeripheral, error: Error?) {
        emit(["ev": "conn", "ok": false, "err": error?.localizedDescription ?? ""]); finish("connect failed")
    }
    func centralManager(_ c: CBCentralManager, didDisconnectPeripheral p: CBPeripheral, error: Error?) {
        emit(["ev": "disconnected", "err": error?.localizedDescription ?? ""])
    }
    func peripheral(_ p: CBPeripheral, didDiscoverServices error: Error?) {
        guard let s = p.services?.first(where: { $0.uuid == midiService }) else {
            emit(["ev": "svc", "ok": false, "err": error?.localizedDescription ?? ""]); finish("no MIDI service"); return
        }
        p.discoverCharacteristics([midiIO], for: s)
    }
    func peripheral(_ p: CBPeripheral, didDiscoverCharacteristicsFor s: CBService, error: Error?) {
        guard let ch = s.characteristics?.first(where: { $0.uuid == midiIO }) else {
            emit(["ev": "chr", "ok": false]); finish("no MIDI I/O"); return
        }
        io = ch
        emit(["ev": "chr", "ok": true, "props": ch.properties.rawValue])
        p.readValue(for: ch)
        p.setNotifyValue(true, for: ch)
    }
    func peripheral(_ p: CBPeripheral, didUpdateNotificationStateFor ch: CBCharacteristic, error: Error?) {
        emit(["ev": "sub", "ok": ch.isNotifying, "err": error?.localizedDescription ?? "", "mtu": p.maximumWriteValueLength(for: .withoutResponse),
              "coremidi": coreMidiDevices()])
        if ch.isNotifying {
            if mode == "run" { DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) { self.play() } }
            else { DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { self.finish("listened") } }
        }
    }
    func peripheral(_ p: CBPeripheral, didUpdateValueFor ch: CBCharacteristic, error: Error?) {
        let at = nowUs()
        guard let d = ch.value, d.count >= 3 else { return }
        parse([UInt8](d), at: at)
    }
    // BLE-MIDI 1.0: header (bit 7, ts high 6 bits), then [timestamp byte (bit 7, ts low 7 bits)] status data...
    func parse(_ b: [UInt8], at: Double) {
        var hi = Int(b[0] & 0x3F)
        var i = 1, ts = 0, lo = -1, status: UInt8 = 0
        var msgs: [String] = []
        while i < b.count {
            if b[i] & 0x80 != 0 {
                let l = Int(b[i] & 0x7F)
                if lo >= 0 && l < lo { hi = (hi + 1) & 0x3F }   // the low part wrapped: the high part went up one
                lo = l
                ts = (hi << 7) | l; i += 1
                guard i < b.count else { break }
                if b[i] & 0x80 != 0 { status = b[i]; i += 1 }
            }
            if status == 0xF8 || status == 0xFA || status == 0xFB || status == 0xFC {
                if status == 0xF8 { rxClock.append(at); rxClockTs.append(ts) }
                msgs.append(String(format: "%02X@%d", status, ts))
                continue
            }
            let n = (status & 0xF0) == 0xC0 || (status & 0xF0) == 0xD0 ? 1 : 2
            guard i + n <= b.count else { break }
            let m = [status] + b[i..<(i + n)]
            msgs.append(m.map { String(format: "%02X", $0) }.joined() + "@\(ts)")
            if (status & 0xE0) == 0x80 { rxNotes.append(msgs.last!) }
            i += n
        }
        if !(msgs.count == 1 && msgs[0].hasPrefix("F8")) { emit(["ev": "rx", "msgs": msgs, "raw": b.map { String(format: "%02X", $0) }.joined()]) }
    }
    func send(_ bytes: [UInt8]) {
        guard let p = target, let ch = io else { return }
        let ms = Int((nowUs() - t0) / 1000) & 0x1FFF
        let pkt: [UInt8] = [0x80 | UInt8(ms >> 7), 0x80 | UInt8(ms & 0x7F)] + bytes
        p.writeValue(Data(pkt), for: ch, type: .withoutResponse)
    }
    func play() {
        // three notes, then BPM clock (24 a quarter) with Start, for the rest of the run, then Stop
        for (k, n) in [60, 64, 67].enumerated() {
            DispatchQueue.main.asyncAfter(deadline: .now() + Double(k) * 0.4) {
                self.send([0x90, UInt8(n), 100]); self.txNotes += 1; emit(["ev": "tx", "msg": String(format: "90%02X64", n)])
            }
            DispatchQueue.main.asyncAfter(deadline: .now() + Double(k) * 0.4 + 0.2) {
                self.send([0x80, UInt8(n), 0]); emit(["ev": "tx", "msg": String(format: "80%02X00", n)])
            }
        }
        let start = DispatchTime.now() + 1.5, period = 60.0 / bpm / 24.0
        let total = max(1, Int((seconds - 3.0) / period))
        DispatchQueue.main.asyncAfter(deadline: start) { self.send([0xFA]); emit(["ev": "tx", "msg": "FA"]) }
        let q = DispatchQueue(label: "clock", qos: .userInteractive)
        q.asyncAfter(deadline: start) {
            let base = nowUs()
            for k in 0..<total {
                let due = base + Double(k) * period * 1e6
                while nowUs() < due { usleep(200) }
                self.txClockAt.append(nowUs())  // (its stamp's time: a gap well under the period = the sender stalled)
                self.send([0xF8]); self.txClock += 1
            }
            self.send([0xFC]); emit(["ev": "tx", "msg": "FC", "clocks": self.txClock])
            DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) { self.finish("done") }
        }
    }
    func stats(_ v: [Double]) -> [String: Double] {
        guard v.count > 2 else { return [:] }
        let d = zip(v.dropFirst(), v).map { $0 - $1 }
        let mean = d.reduce(0, +) / Double(d.count)
        let sd = (d.map { ($0 - mean) * ($0 - mean) }.reduce(0, +) / Double(d.count)).squareRoot()
        return ["n": Double(d.count), "mean_us": mean, "sd_us": sd, "min_us": d.min()!, "max_us": d.max()!]
    }
    func finish(_ why: String) {
        var tsUs: [Double] = []
        var acc = 0, last = -1
        for t in rxClockTs { if last >= 0 { acc += (t - last + 8192) % 8192 }; last = t; tsUs.append(Double(acc) * 1000) }
        emit(["ev": "done", "why": why, "advertisers": anySeen.count, "tx_notes": txNotes, "tx_clock": txClock, "rx_notes": rxNotes, "rx_clock": rxClock.count,
              "tx_clock_sent": stats(txClockAt), "rx_clock_arrival": stats(rxClock), "rx_clock_timestamp": stats(tsUs), "coremidi": coreMidiDevices()])
        if let p = target { cm.cancelPeripheralConnection(p) }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { exit(0) }
    }
}

let args = CommandLine.arguments
let mode = args.count > 1 ? args[1] : "scan"
let secs = args.count > 2 ? Double(args[2]) ?? 10 : 10
let bpm = args.count > 3 ? Double(args[3]) ?? 120 : 120
let probe = Probe(mode: mode, seconds: secs, bpm: bpm)
DispatchQueue.main.asyncAfter(deadline: .now() + secs + 40) { probe.finish("timeout") }
RunLoop.main.run()
