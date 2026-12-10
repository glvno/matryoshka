// SPDX-License-Identifier: GPL-3.0-only
// Bluetooth MIDI rig tool (#594 spike, #1767, #595; macOS only, not run in CI): find the FM-1 advertising the BLE-MIDI
// service and talk BLE-MIDI to it from the Mac with CoreBluetooth alone (no pairing UI, no Audio MIDI Setup), so a run
// needs nobody at the Mac; or be the BLE-MIDI peripheral an FM-1 with FM-1 LINK ON connects to (#595: the test rig as
// the central, with no second FM-1).
//   swift tools/ble_midi_probe.swift scan [SECONDS]          every advertiser of the BLE-MIDI service (and any "Matryosh..."),
//                                                            under the name the Mac lists it by
//   swift tools/ble_midi_probe.swift run [SECONDS] [BPM]     connect, subscribe, send notes and clock, log what comes back
//   swift tools/ble_midi_probe.swift listen [SECONDS]        connect, subscribe, send nothing, log what comes (the FM-1's out)
//   swift tools/ble_midi_probe.swift peripheral [SECONDS] [BPM] [NAME]
//                                                            advertise the BLE-MIDI service as NAME (default "Matryosh",
//                                                            an FM-1's advert name, which FM-1 LINK takes for an FM-1: the
//                                                            Mac puts a name of 8 characters in its advert beside the
//                                                            service, and answers scan requests with empty scan responses,
//                                                            so a longer name never reaches an FM-1, #1814), wait for a central
//                                                            to subscribe, then send notes and clock as `run` does, as
//                                                            notifications, and log what it writes (the FM-1's MIDI out);
//                                                            SECONDS of play after the subscription (it waits up to 120 s)
// Every mode prints one JSON line per event to stdout ("ev": adv / conn / sub / rx / tx / coremidi / done) and a
// summary; the receive side keeps each BLE-MIDI message with the Mac's arrival time (mach_absolute_time, us) and the
// packet's 13-bit timestamp, so clock jitter can be measured both ways (the FM-1 logs its clock arrivals: `m1_link.py
// midilog`; its link, spacing and FM-1 LINK's state: `m1_link.py ble`, DIAG 210, 215). A low timestamp part smaller than
// the one before it in the same packet means the high part went up one (BLE-MIDI 1.0); before #1767 this tool missed that
// and read such messages 128 ms early. As a peripheral the Mac advertises from its public address (bluetoothd's log,
// #1814), which does not change, so an FM-1 that remembered the Mac (FM-1 LINK's memory) finds it again at any time.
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

// what both roles keep: the MIDI that came in (its arrival and its BLE-MIDI timestamp), and the notes and clock they send
class MidiLog: NSObject {
    let seconds: Double, bpm: Double
    var rxClock: [Double] = []          // Mac arrival of each F8, us
    var rxClockTs: [Int] = []           // its BLE-MIDI timestamp, ms (13 bits)
    var rxNotes: [String] = []
    var txClock = 0, txNotes = 0
    var txClockAt: [Double] = []        // when each F8 was stamped and sent, us
    var playing = false
    init(seconds: Double, bpm: Double) {
        self.seconds = seconds; self.bpm = bpm
        super.init()
    }
    // BLE-MIDI 1.0: header (bit 7, ts high 6 bits), then [timestamp byte (bit 7, ts low 7 bits)] status data...
    func parse(_ b: [UInt8], at: Double) {
        guard b.count >= 3 else { return }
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
    func packet(_ bytes: [UInt8]) -> Data {
        let ms = Int((nowUs() - t0) / 1000) & 0x1FFF
        return Data([0x80 | UInt8(ms >> 7), 0x80 | UInt8(ms & 0x7F)] + bytes)
    }
    func send(_ bytes: [UInt8]) {}      // (each role's way out: a write, or a notification)
    func play() {
        // three notes, then BPM clock (24 a quarter) with Start, for the rest of the run, then Stop
        guard !playing else { return }
        playing = true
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
        // Start from the clock's own queue, right before the first clock (#1842: sent from the main queue at the same
        // deadline it raced the first clock, and when the clock went first the FM-1 rightly took the next one as the
        // downbeat: every step a tick late against this grid)
        let q = DispatchQueue(label: "clock", qos: .userInteractive)
        q.asyncAfter(deadline: start) {
            let base = nowUs()
            for k in 0..<total {
                let due = base + Double(k) * period * 1e6
                while nowUs() < due { usleep(200) }
                if k == 0 { self.send([0xFA]); DispatchQueue.main.async { emit(["ev": "tx", "msg": "FA"]) } }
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
    func summary(_ why: String) -> [String: Any] {
        var tsUs: [Double] = []
        var acc = 0, last = -1
        for t in rxClockTs { if last >= 0 { acc += (t - last + 8192) % 8192 }; last = t; tsUs.append(Double(acc) * 1000) }
        return ["ev": "done", "why": why, "tx_notes": txNotes, "tx_clock": txClock, "rx_notes": rxNotes, "rx_clock": rxClock.count,
                "tx_clock_sent": stats(txClockAt), "rx_clock_arrival": stats(rxClock), "rx_clock_timestamp": stats(tsUs),
                "coremidi": coreMidiDevices()]
    }
    func finish(_ why: String) {
        emit(summary(why))
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { exit(0) }
    }
}

// the Mac as the central: connect to the FM-1 (scan / run / listen)
final class Probe: MidiLog, CBCentralManagerDelegate, CBPeripheralDelegate {
    let mode: String
    var cm: CBCentralManager!
    var target: CBPeripheral?
    var io: CBCharacteristic?
    var seen: [UUID: String] = [:]
    var anySeen = Set<UUID>()           // every advertiser heard (proves the Bluetooth permission)
    init(mode: String, seconds: Double, bpm: Double) {
        self.mode = mode
        super.init(seconds: seconds, bpm: bpm)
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
        guard midi || name.lowercased().hasPrefix("matryosh") else { return }
        let listed = p.name ?? ""                       // (the name macOS lists the device by)
        if seen[p.identifier] == nil || seen[p.identifier] != name + "\u{0}" + listed {
            seen[p.identifier] = name + "\u{0}" + listed
            emit(["ev": "adv", "name": name, "listed": listed, "id": p.identifier.uuidString, "rssi": rssi.intValue, "midi_service": midi,
                  "connectable": (a[CBAdvertisementDataIsConnectable] as? NSNumber)?.boolValue ?? false])
        }
        if mode != "scan", target == nil, midi, name.lowercased().hasPrefix("matryosh") {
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
        guard let d = ch.value else { return }
        parse([UInt8](d), at: at)
    }
    override func send(_ bytes: [UInt8]) {
        guard let p = target, let ch = io else { return }
        p.writeValue(packet(bytes), for: ch, type: .withoutResponse)
    }
    override func summary(_ why: String) -> [String: Any] {
        var s = super.summary(why)
        s["advertisers"] = anySeen.count
        return s
    }
    override func finish(_ why: String) {
        if let p = target { cm.cancelPeripheralConnection(p) }
        super.finish(why)
    }
}

// the Mac as the peripheral: the BLE-MIDI service an FM-1 with FM-1 LINK ON connects to (#595)
final class Host: MidiLog, CBPeripheralManagerDelegate {
    let name: String
    var pm: CBPeripheralManager!
    var io: CBMutableCharacteristic!
    var central: CBCentral?
    var notifyFailed = 0
    init(seconds: Double, bpm: Double, name: String) {
        self.name = name
        super.init(seconds: seconds, bpm: bpm)
        pm = CBPeripheralManager(delegate: self, queue: DispatchQueue(label: "ble"))
    }
    func peripheralManagerDidUpdateState(_ m: CBPeripheralManager) {
        emit(["ev": "state", "state": m.state.rawValue, "auth": CBManager.authorization.rawValue])
        guard m.state == .poweredOn else { return }
        // BLE-MIDI 1.0: read (an empty value), write without response, notify; no encryption asked (an FM-1 does not pair)
        io = CBMutableCharacteristic(type: midiIO, properties: [.read, .writeWithoutResponse, .notify], value: nil,
                                     permissions: [.readable, .writeable])
        let s = CBMutableService(type: midiService, primary: true)
        s.characteristics = [io]
        m.add(s)
    }
    func peripheralManager(_ m: CBPeripheralManager, didAdd s: CBService, error: Error?) {
        if let e = error { emit(["ev": "svc", "ok": false, "err": e.localizedDescription]); finish("service refused"); return }
        m.startAdvertising([CBAdvertisementDataServiceUUIDsKey: [midiService], CBAdvertisementDataLocalNameKey: name])
    }
    func peripheralManagerDidStartAdvertising(_ m: CBPeripheralManager, error: Error?) {
        emit(["ev": "adv", "ok": error == nil, "name": name, "err": error?.localizedDescription ?? ""])
        if error != nil { finish("advertising refused"); return }
        DispatchQueue.main.asyncAfter(deadline: .now() + 120) { if self.central == nil { self.finish("no central subscribed") } }
    }
    func peripheralManager(_ m: CBPeripheralManager, didReceiveRead r: CBATTRequest) {
        r.value = Data()                // (BLE-MIDI: a read answers no MIDI)
        m.respond(to: r, withResult: .success)
    }
    func peripheralManager(_ m: CBPeripheralManager, didReceiveWrite rs: [CBATTRequest]) {
        let at = nowUs()
        for r in rs where r.characteristic.uuid == midiIO { if let d = r.value { parse([UInt8](d), at: at) } }
    }
    func peripheralManager(_ m: CBPeripheralManager, central c: CBCentral, didSubscribeTo ch: CBCharacteristic) {
        central = c
        m.stopAdvertising()
        emit(["ev": "sub", "ok": true, "central": c.identifier.uuidString, "mtu": c.maximumUpdateValueLength])
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.0) { self.play() }
    }
    func peripheralManager(_ m: CBPeripheralManager, central c: CBCentral, didUnsubscribeFrom ch: CBCharacteristic) {
        emit(["ev": "unsub", "central": c.identifier.uuidString])
    }
    override func send(_ bytes: [UInt8]) {      // a notification; a full queue counts and drops it (MIDI is not retried)
        guard let c = central else { return }
        if !pm.updateValue(packet(bytes), for: io, onSubscribedCentrals: [c]) { notifyFailed += 1 }
    }
    override func summary(_ why: String) -> [String: Any] {
        var s = super.summary(why)
        s["notify_queue_full"] = notifyFailed
        return s
    }
}

let args = CommandLine.arguments
let mode = args.count > 1 ? args[1] : "scan"
let secs = args.count > 2 ? Double(args[2]) ?? 10 : 10
let bpm = args.count > 3 ? Double(args[3]) ?? 120 : 120
let log: MidiLog = mode == "peripheral" ? Host(seconds: secs, bpm: bpm, name: args.count > 4 ? args[4] : "Matryosh")
                                        : Probe(mode: mode, seconds: secs, bpm: bpm)
DispatchQueue.main.asyncAfter(deadline: .now() + secs + (mode == "peripheral" ? 160 : 40)) { log.finish("timeout") }
RunLoop.main.run()
