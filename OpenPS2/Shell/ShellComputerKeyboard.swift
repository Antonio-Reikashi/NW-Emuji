// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import GameController
import UIKit

final class ShellComputerKeyboardView: UIView {
    private final class Key: UILabel {
        let second = UILabel()
        override init(frame: CGRect) {
            super.init(frame: frame)
            textAlignment = .center
            adjustsFontSizeToFitWidth = true
            minimumScaleFactor = 0.4
            baselineAdjustment = .alignCenters
            layer.cornerRadius = 6
            layer.cornerCurve = .continuous
            layer.masksToBounds = true
            second.textAlignment = .center
            second.adjustsFontSizeToFitWidth = true
            second.minimumScaleFactor = 0.4
            addSubview(second)
            isAccessibilityElement = true
            accessibilityTraits = [.keyboardKey]
        }
        @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
        override func layoutSubviews() {
            super.layoutSubviews()
            second.frame = CGRect(x: 2, y: 1, width: max(0, bounds.width - 4), height: bounds.height * 0.32)
        }
    }

    private let rows: [[NWComputerKeyInfo]]
    private let console: ShellConsole
    private var keys: [String: Key] = [:]
    private var places: [NWComputerKeyPlace] = []
    private var state: NWComputerKeyboardState
    private var touches: [ObjectIdentifier: Int] = [:]
    private var nextTouch = 0
    private var closing: Set<ObjectIdentifier> = []
    var changed: ((Set<String>) -> Void)?
    var closed: (() -> Void)?
    var over = false { didSet { if over != oldValue { paint() } } }

    init(system: GameSystem, console: ShellConsole) {
        let map = NWComputerKeymap(system)
        rows = map.rows()
        self.console = console
        state = NWComputerKeyboardState(sticky: Set(map.keys.filter(\.sticky).map(\.id)))
        super.init(frame: .zero)
        isMultipleTouchEnabled = true
        accessibilityIdentifier = "nw.computer.keyboard"
        for info in map.keys {
            let key = Key()
            key.text = info.label == " " ? "␣" : info.label.replacingOccurrences(of: " ", with: "\n")
            key.numberOfLines = key.text?.contains("\n") == true ? 2 : 1
            key.second.text = info.shifted
            key.accessibilityLabel = info.id
            keys[info.id] = key
            addSubview(key)
        }
        let close = Key()
        close.text = "⌄"
        close.accessibilityLabel = L("Chiudi la tastiera")
        close.accessibilityTraits = [.button]
        keys[NWComputerKeyboardLayout.close] = close
        addSubview(close)
        paint()
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func layoutSubviews() {
        super.layoutSubviews()
        places = NWComputerKeyboardLayout.places(rows, in: bounds)
        for place in places {
            guard let key = keys[place.id] else { continue }
            key.frame = place.frame
            let small = place.frame.width < 34
            key.font = .systemFont(ofSize: key.numberOfLines == 2 ? (small ? 7.5 : 8.5) : small ? 14 : 16, weight: .medium)
            key.second.font = .systemFont(ofSize: small ? 9 : 10)
        }
    }

    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool { NWComputerKeyboardLayout.hit(point, places) != nil }

    private func paint() {
        let down = state.down
        for (id, key) in keys {
            let on = down.contains(id), locked = state.modifiers[id] == .locked
            key.backgroundColor = (locked ? UIColor(ShellTheme.gold) : on ? UIColor(ShellTheme.mint) : UIColor(ShellTheme.padBase)).withAlphaComponent(over ? on ? 0.75 : 0.42 : 0.95)
            key.textColor = on ? UIColor(ShellTheme.stage) : UIColor(ShellTheme.ink)
            key.second.textColor = key.textColor.withAlphaComponent(0.7)
            key.accessibilityValue = locked ? L("Bloccato") : on ? L("Premuto") : nil
        }
    }

    private func sync() {
        paint()
        changed?(state.down)
    }

    func release() {
        touches.removeAll()
        closing.removeAll()
        state.clear()
        sync()
    }

    override func touchesBegan(_ set: Set<UITouch>, with event: UIEvent?) {
        for touch in set {
            guard let id = NWComputerKeyboardLayout.hit(touch.location(in: self), places) else { continue }
            if id == NWComputerKeyboardLayout.close { closing.insert(ObjectIdentifier(touch)); continue }
            nextTouch += 1
            touches[ObjectIdentifier(touch)] = nextTouch
            state.press(id, touch: nextTouch)
            ShellKeyTap.play(ShellKeyVibration(console).level, 0.4)
        }
        sync()
    }
    override func touchesMoved(_ set: Set<UITouch>, with event: UIEvent?) {
        let before = state.down
        for touch in set {
            guard let number = touches[ObjectIdentifier(touch)], let id = NWComputerKeyboardLayout.hit(touch.location(in: self), places), id != NWComputerKeyboardLayout.close else { continue }
            state.move(touch: number, to: id)
        }
        if state.down != before { sync() }
    }
    override func touchesEnded(_ set: Set<UITouch>, with event: UIEvent?) {
        let leaving = set.contains { closing.remove(ObjectIdentifier($0)) != nil && NWComputerKeyboardLayout.hit($0.location(in: self), places) == NWComputerKeyboardLayout.close }
        lift(set)
        if leaving { release(); closed?() }
    }
    override func touchesCancelled(_ set: Set<UITouch>, with event: UIEvent?) {
        for touch in set { closing.remove(ObjectIdentifier(touch)) }
        lift(set)
    }
    private func lift(_ set: Set<UITouch>) {
        for touch in set { if let number = touches.removeValue(forKey: ObjectIdentifier(touch)) { state.lift(touch: number) } }
        sync()
    }
}

final class ShellComputerPointerSurface: UIView {
    private var pointer = NWComputerPointer()
    private var numbers: [ObjectIdentifier: Int] = [:]
    private var number = 0
    private var lastTap = (time: -1.0, point: CGPoint.zero)
    var moved: ((Double, Double) -> Void)?
    var buttons: ((UInt32) -> Void)?
    var clicked: ((UInt32) -> Void)?
    var grabbed: (() -> Void)?

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        backgroundColor = .clear
        isAccessibilityElement = true
        accessibilityLabel = L("Mouse")
        accessibilityHint = L("Trascina per muovere il puntatore. Tocca per il tasto sinistro, con due dita per il destro. Tocca due volte e tieni il dito per trascinare.")
        accessibilityTraits = [.allowsDirectInteraction]
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private func send(_ event: NWComputerPointer.Event) {
        switch event {
        case .move(let x, let y): moved?(x, y)
        case .click(let button): clicked?(button)
        case .buttons(let held): buttons?(held)
        case .none: break
        }
    }

    func release() {
        numbers.removeAll()
        send(pointer.cancel())
    }

    override func touchesBegan(_ set: Set<UITouch>, with event: UIEvent?) {
        for touch in set {
            if touch.type == .indirectPointer { grabbed?(); continue }
            number += 1
            numbers[ObjectIdentifier(touch)] = number
            let point = touch.location(in: self)
            let again = touch.timestamp - lastTap.time < 0.35 && hypot(point.x - lastTap.point.x, point.y - lastTap.point.y) < 44
            send(pointer.down(number, point, time: touch.timestamp, held: again))
        }
    }
    override func touchesMoved(_ set: Set<UITouch>, with event: UIEvent?) {
        for touch in set { if let finger = numbers[ObjectIdentifier(touch)] { send(pointer.moved(finger, touch.location(in: self))) } }
    }
    override func touchesEnded(_ set: Set<UITouch>, with event: UIEvent?) {
        for touch in set {
            guard let finger = numbers.removeValue(forKey: ObjectIdentifier(touch)) else { continue }
            let result = pointer.up(finger, time: touch.timestamp)
            if result == .click(1) { lastTap = (touch.timestamp, touch.location(in: self)) }
            send(result)
        }
    }
    override func touchesCancelled(_ set: Set<UITouch>, with event: UIEvent?) { release() }
}

@MainActor
final class ShellComputerMouse {
    private var mice: [GCMouse] = []
    private var held: UInt32 = 0
    var moved: ((Double, Double) -> Void)?
    var buttons: ((UInt32) -> Void)?
    var connected: Bool { !mice.isEmpty }

    func connect() {
        disconnect()
        mice = GCMouse.mice()
        for mouse in mice {
            guard let input = mouse.mouseInput else { continue }
            input.mouseMovedHandler = { [weak self] _, x, y in
                DispatchQueue.main.async { MainActor.assumeIsolated { self?.moved?(Double(x), Double(-y)) } }
            }
            input.leftButton.pressedChangedHandler = { [weak self] _, _, on in
                DispatchQueue.main.async { MainActor.assumeIsolated { self?.press(1, on) } }
            }
            input.rightButton?.pressedChangedHandler = { [weak self] _, _, on in
                DispatchQueue.main.async { MainActor.assumeIsolated { self?.press(2, on) } }
            }
        }
    }

    private func press(_ bit: UInt32, _ on: Bool) {
        held = on ? held | bit : held & ~bit
        buttons?(held)
    }

    func disconnect() {
        for mouse in mice {
            mouse.mouseInput?.mouseMovedHandler = nil
            mouse.mouseInput?.leftButton.pressedChangedHandler = nil
            mouse.mouseInput?.rightButton?.pressedChangedHandler = nil
        }
        mice = []
        if held != 0 { held = 0; buttons?(0) }
    }
}
#endif
