// Talks to the keyboard over USB MIDI. noface_tool download: restart it into USB download mode. noface_tool panel: its readings.
import CoreMIDI
import Foundation

func name(_ e: MIDIEndpointRef) -> String {
  var n: Unmanaged<CFString>?
  MIDIObjectGetStringProperty(e, kMIDIPropertyName, &n)
  return (n?.takeRetainedValue() as String?) ?? ""
}

// The keyboard names itself Noface. NOFACE_PORT=FoxWizard reaches one still running a build from before the name.
let match = ProcessInfo.processInfo.environment["NOFACE_PORT"] ?? "Noface"
var client = MIDIClientRef(), inPort = MIDIPortRef(), outPort = MIDIPortRef()
MIDIClientCreate("noface_tool" as CFString, nil, nil, &client)
var reply: [UInt8] = []
MIDIInputPortCreateWithBlock(client, "in" as CFString, &inPort) { list, _ in
  var p = list.pointee.packet
  for _ in 0..<list.pointee.numPackets {
    let bytes = withUnsafeBytes(of: p.data) { Array($0.prefix(Int(p.length))) }
    DispatchQueue.main.async { reply += bytes }
    p = MIDIPacketNext(&p).pointee
  }
}
MIDIOutputPortCreate(client, "out" as CFString, &outPort)
guard let dest = (0..<MIDIGetNumberOfDestinations()).map(MIDIGetDestination).first(where: { name($0).contains(match) }),
      let src = (0..<MIDIGetNumberOfSources()).map(MIDIGetSource).first(where: { name($0).contains(match) }) else {
  print("No \(match) MIDI port. Is the keyboard on USB with USB Port set to Device?"); exit(2)
}
MIDIPortConnectSource(inPort, src, nil)

func send(_ bytes: [UInt8]) {
  var list = MIDIPacketList()
  let pkt = MIDIPacketListInit(&list)
  _ = MIDIPacketListAdd(&list, MemoryLayout<MIDIPacketList>.size, pkt, 0, bytes.count, bytes)
  MIDISend(outPort, dest, &list)
}

func wait(_ seconds: Double) { RunLoop.main.run(until: Date().addingTimeInterval(seconds)) }

switch CommandLine.arguments.dropFirst().first ?? "" {
case "download":
  send([0xF0, 0x7D, 0x4D, 0x5B] + Array("FLASH".utf8) + [0xF7])
  wait(0.3)
  print("Asked the keyboard to restart into download mode")
case "panel":
  send([0xF0, 0x7D, 0x4D, 0x59, 0xF7])
  wait(1.0)
  guard let start = reply.firstIndex(of: 0xF0), reply.count >= start + 19, reply[start + 3] == 0x5A else { print("No answer"); exit(1) }
  let d = Array(reply[(start + 4)...])
  func two(_ i: Int) -> Int { Int(d[i]) | Int(d[i + 1]) << 7 }
  let screen = d[0] == 0 ? "no screen answers" : String(format: "answers at 0x%02X", d[0])
  print("Screen: \(screen)")
  print("Battery: \(two(1)) mV")
  print("Velocity pot: \(two(3)) of 4095")
  print("Ceiling pot: \(two(5)) of 4095")
  print("Stick X: \(two(7)) of 4095, Y: \(two(9)) of 4095")
  print("Stick Left: \(d[11] == 1 ? "CC7" : "CC11"), Spare: \(["Looper", "Panic", "Sustain"][Int(min(d[12], 2))]), Octave: \(Int(d[13]) - 2)")
default:
  print("noface_tool download | panel"); exit(2)
}
