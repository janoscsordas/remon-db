// Clicks or drags with the real mouse pointer, for dev/try-mac.sh: mouse click X Y | mouse drag X Y DX DY
import CoreGraphics
import Foundation

let a = CommandLine.arguments
let n = a.dropFirst(2).compactMap { Double($0) }
func send(_ type: CGEventType, _ x: Double, _ y: Double) {
    CGEvent(mouseEventSource: nil, mouseType: type, mouseCursorPosition: CGPoint(x: x, y: y), mouseButton: .left)?.post(tap: .cghidEventTap)
    usleep(40_000)
}
send(.mouseMoved, n[0], n[1])
send(.leftMouseDown, n[0], n[1])
if a[1] == "drag" {
    for i in 1...10 { send(.leftMouseDragged, n[0] + n[2] * Double(i) / 10, n[1] + n[3] * Double(i) / 10) }
    send(.leftMouseUp, n[0] + n[2], n[1] + n[3])
} else {
    send(.leftMouseUp, n[0], n[1])
}
