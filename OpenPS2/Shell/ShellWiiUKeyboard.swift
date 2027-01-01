// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

func WKL(_ key: String) -> String { NSLocalizedString(key, tableName: "WiiUKeyboard", comment: "") }

@MainActor
enum ShellWiiUKeyboard {
    enum Kind: Sendable { case text, number, password }

    struct Request: Sendable {
        var initial: String
        var hint: String
        var maxLength: Int
        var kind: Kind
        var language: Int

        nonisolated init(_ raw: wiiuc_text_request) {
            initial = raw.initial.map { String(cString: $0) } ?? ""
            hint = raw.hint.map { String(cString: $0) } ?? ""
            maxLength = Int(raw.max_length)
            switch raw.type {
            case Int32(WIIUC_TEXT_PASSWORD): kind = .password
            case Int32(WIIUC_TEXT_NUMBER): kind = .number
            default: kind = .text
            }
            language = Int(raw.language)
        }

        nonisolated var languagePrefix: String? {
            switch language {
            case 0: "ja"
            case 1: "en"
            case 2: "fr"
            case 3: "de"
            case 4: "it"
            case 5: "es"
            case 6: "zh-Hans"
            case 7: "ko"
            case 8: "nl"
            case 9: "pt"
            case 10: "ru"
            case 11: "zh-Hant"
            default: nil
            }
        }
    }

    nonisolated static let engineCallback: wiiuc_text_fn = { _, raw in
        let request = raw.map { Request($0.pointee) }
        DispatchQueue.main.async {
            MainActor.assumeIsolated { ShellWiiUSession.current?.textRequested(request) }
        }
    }

    private static weak var shown: ShellWiiUKeyboardController?

    static var isShown: Bool { shown != nil }

    static func show(_ request: Request, from host: UIViewController, finished: @escaping @MainActor (String?) -> Void) {
        close()
        var top = host
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        let sheet = ShellWiiUKeyboardController(request: request) { text in
            shown = nil
            if let text { _ = text.withCString { wiiuc_submit_text($0) } } else { _ = wiiuc_submit_text(nil) }
            finished(text)
        }
        shown = sheet
        top.present(sheet, animated: true)
    }

    static func close() {
        guard let sheet = shown else { return }
        shown = nil
        sheet.dismissQuietly()
    }

    static func limited(_ text: String, to maxLength: Int, kind: Kind) -> String {
        var value = kind == .number ? String(text.unicodeScalars.filter { ("0"..."9").contains($0) }.map(Character.init)) : text
        if maxLength > 0 { while value.utf16.count > maxLength { value.removeLast() } }
        return value
    }

#if NW_TOOLS_DEV_IMPORT
    static func dev(_ argument: String) {
        guard let sheet = shown else { return }
        if argument == "ok" { sheet.confirm() }
        else if argument == "cancel" { sheet.cancel() }
        else if argument.hasPrefix("type:") { sheet.type(String(argument.dropFirst(5))) }
        else if argument == "clear" { sheet.type(nil) }
    }
#endif
}

final class ShellWiiUTextField: UITextField {
    var preferredLanguage: String?
    private var switched = false
    private var settling = 0

    func settle() {
        settling += 1
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { [weak self] in self?.settling -= 1 }
    }
    private var watch: NSObjectProtocol?

    override var textInputMode: UITextInputMode? {
        if !switched, let prefix = preferredLanguage,
           let mode = UITextInputMode.activeInputModes.first(where: { $0.primaryLanguage?.hasPrefix(prefix) == true }) {
            return mode
        }
        return super.textInputMode
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window != nil, watch == nil {
            watch = NotificationCenter.default.addObserver(forName: UITextInputMode.currentInputModeDidChangeNotification, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated {
                    guard let self, self.isFirstResponder, self.settling == 0 else { return }
                    self.switched = true
                }
            }
        } else if window == nil, let watch {
            NotificationCenter.default.removeObserver(watch)
            self.watch = nil
        }
    }
}

final class ShellWiiUKeyboardController: UIViewController, UITextFieldDelegate {
    private let request: ShellWiiUKeyboard.Request
    private var finish: ((String?) -> Void)?
    private let card = UIView()
    private let field = ShellWiiUTextField()
    private let well = UIView()
    private let titleLabel = UILabel()
    private let hintLabel = UILabel()
    private let counter = UILabel()
    private let okButton = UIButton(type: .system)
    private let cancelButton = UIButton(type: .system)
    private let header = UIStackView()
    private let buttons = UIStackView()
    private let row = UIStackView()
    private let stack = UIStackView()
    private var insets: [NSLayoutConstraint] = []
    private var widest: NSLayoutConstraint?
    private var compactButtons: [NSLayoutConstraint] = []
    private var compact: Bool?

    init(request: ShellWiiUKeyboard.Request, finish: @escaping (String?) -> Void) {
        self.request = request
        self.finish = finish
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .overFullScreen
        modalTransitionStyle = .crossDissolve
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override var keyCommands: [UIKeyCommand]? {
        [UIKeyCommand(input: UIKeyCommand.inputEscape, modifierFlags: [], action: #selector(escapePressed))]
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor.black.withAlphaComponent(0.55)
        view.accessibilityViewIsModal = true

        card.backgroundColor = UIColor(ShellTheme.paper)
        card.layer.cornerRadius = 22
        card.layer.cornerCurve = .continuous
        card.layer.borderWidth = 1
        card.layer.borderColor = UIColor(ShellTheme.gold).withAlphaComponent(0.35).cgColor
        card.translatesAutoresizingMaskIntoConstraints = false
        view.addSubview(card)

        titleLabel.text = WKL("Scrivi il testo")
        titleLabel.font = UIFontMetrics(forTextStyle: .headline).scaledFont(for: .systemFont(ofSize: 18, weight: .semibold))
        titleLabel.adjustsFontForContentSizeCategory = true
        titleLabel.textColor = UIColor(ShellTheme.gold)
        titleLabel.numberOfLines = 2
        titleLabel.accessibilityTraits = .header

        hintLabel.text = request.hint
        hintLabel.font = .preferredFont(forTextStyle: .subheadline)
        hintLabel.adjustsFontForContentSizeCategory = true
        hintLabel.textColor = UIColor(ShellTheme.muted)
        hintLabel.numberOfLines = 0

        well.backgroundColor = UIColor(ShellTheme.control)
        well.layer.cornerRadius = 12
        well.layer.cornerCurve = .continuous
        well.layer.borderWidth = 1.5
        well.layer.borderColor = UIColor(ShellTheme.gold).cgColor
        well.setContentHuggingPriority(.defaultLow, for: .horizontal)
        field.translatesAutoresizingMaskIntoConstraints = false
        well.addSubview(field)

        field.delegate = self
        field.text = ShellWiiUKeyboard.limited(request.initial, to: request.maxLength, kind: request.kind)
        field.font = UIFontMetrics(forTextStyle: .body).scaledFont(for: .systemFont(ofSize: 20, weight: .regular))
        field.adjustsFontForContentSizeCategory = true
        field.textColor = UIColor(ShellTheme.ink)
        field.tintColor = UIColor(ShellTheme.gold)
        field.attributedPlaceholder = NSAttributedString(string: request.hint.isEmpty ? WKL("Testo") : request.hint,
                                                         attributes: [.foregroundColor: UIColor(ShellTheme.muted).withAlphaComponent(0.7)])
        field.clearButtonMode = .whileEditing
        field.autocorrectionType = .no
        field.spellCheckingType = .no
        field.smartQuotesType = .no
        field.smartDashesType = .no
        field.autocapitalizationType = .none
        field.returnKeyType = .done
        field.keyboardAppearance = .dark
        field.isSecureTextEntry = request.kind == .password
        field.keyboardType = request.kind == .number ? .numberPad : .default
        field.preferredLanguage = request.kind == .text ? request.languagePrefix : nil
        field.accessibilityIdentifier = "nw.wiiu.text"
        field.addAction(UIAction { [weak self] _ in self?.edited() }, for: .editingChanged)

        counter.font = .monospacedDigitSystemFont(ofSize: UIFont.preferredFont(forTextStyle: .footnote).pointSize, weight: .medium)
        counter.textAlignment = .right
        counter.setContentHuggingPriority(.required, for: .horizontal)
        counter.setContentCompressionResistancePriority(.required, for: .horizontal)

        style(cancelButton, title: L("Annulla"), filled: false)
        style(okButton, title: L("OK"), filled: true)
        cancelButton.addAction(UIAction { [weak self] _ in self?.cancel() }, for: .touchUpInside)
        okButton.addAction(UIAction { [weak self] _ in self?.confirm() }, for: .touchUpInside)

        header.addArrangedSubview(titleLabel)
        header.addArrangedSubview(counter)
        header.alignment = .firstBaseline
        header.spacing = 12
        buttons.distribution = .fillEqually
        buttons.spacing = 12
        row.alignment = .fill
        row.spacing = 10
        stack.axis = .vertical
        stack.translatesAutoresizingMaskIntoConstraints = false
        card.addSubview(stack)

        let centered = card.centerYAnchor.constraint(equalTo: view.safeAreaLayoutGuide.centerYAnchor)
        centered.priority = .defaultLow
        let wide = card.widthAnchor.constraint(equalTo: view.safeAreaLayoutGuide.widthAnchor, constant: -32)
        wide.priority = .defaultHigh
        let widest = card.widthAnchor.constraint(lessThanOrEqualToConstant: 480)
        self.widest = widest
        insets = [
            stack.topAnchor.constraint(equalTo: card.topAnchor, constant: 20),
            card.bottomAnchor.constraint(equalTo: stack.bottomAnchor, constant: 20),
            stack.leadingAnchor.constraint(equalTo: card.leadingAnchor, constant: 20),
            card.trailingAnchor.constraint(equalTo: stack.trailingAnchor, constant: 20),
        ]
        compactButtons = [
            okButton.widthAnchor.constraint(greaterThanOrEqualToConstant: 96),
            cancelButton.widthAnchor.constraint(equalTo: okButton.widthAnchor),
        ]
        NSLayoutConstraint.activate(insets + [
            card.centerXAnchor.constraint(equalTo: view.centerXAnchor),
            widest,
            card.widthAnchor.constraint(lessThanOrEqualTo: view.safeAreaLayoutGuide.widthAnchor, constant: -24),
            wide,
            centered,
            card.bottomAnchor.constraint(lessThanOrEqualTo: view.keyboardLayoutGuide.topAnchor, constant: -12),
            card.topAnchor.constraint(greaterThanOrEqualTo: view.safeAreaLayoutGuide.topAnchor, constant: 8),
            field.topAnchor.constraint(equalTo: well.topAnchor, constant: 12),
            field.bottomAnchor.constraint(equalTo: well.bottomAnchor, constant: -12),
            field.leadingAnchor.constraint(equalTo: well.leadingAnchor, constant: 14),
            field.trailingAnchor.constraint(equalTo: well.trailingAnchor, constant: -8),
            okButton.heightAnchor.constraint(greaterThanOrEqualToConstant: 46),
        ])
        arrange(compact: false)
        updateCounter()
    }

    override func viewWillLayoutSubviews() {
        super.viewWillLayoutSubviews()
        arrange(compact: view.bounds.height < 480 && view.bounds.width > view.bounds.height)
    }

    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        field.settle()
        super.viewWillTransition(to: size, with: coordinator)
    }

    override func viewWillAppear(_ animated: Bool) {
        super.viewWillAppear(animated)
        field.becomeFirstResponder()
    }

    private func arrange(compact: Bool) {
        guard compact != self.compact else { return }
        self.compact = compact
        let focused = field.isFirstResponder
        field.settle()
        defer { if focused { field.becomeFirstResponder() } }
        for view in stack.arrangedSubviews + buttons.arrangedSubviews + row.arrangedSubviews { view.removeFromSuperview() }
        let margin: CGFloat = compact ? 14 : 20
        for constraint in insets { constraint.constant = margin }
        widest?.constant = compact ? 720 : 480
        if compact {
            for view in [cancelButton, well, okButton] { row.addArrangedSubview(view) }
            for view in [header, row] { stack.addArrangedSubview(view) }
            stack.spacing = 10
            NSLayoutConstraint.activate(compactButtons)
        } else {
            NSLayoutConstraint.deactivate(compactButtons)
            for view in [cancelButton, okButton] { buttons.addArrangedSubview(view) }
            for view in [header, hintLabel, well, buttons] { stack.addArrangedSubview(view) }
            hintLabel.isHidden = request.hint.isEmpty
            stack.spacing = 14
            stack.setCustomSpacing(18, after: well)
        }
    }

    private func style(_ button: UIButton, title: String, filled: Bool) {
        var config = filled ? UIButton.Configuration.filled() : UIButton.Configuration.gray()
        config.title = title
        config.cornerStyle = .large
        config.baseBackgroundColor = filled ? UIColor(ShellTheme.gold) : UIColor(ShellTheme.control)
        config.baseForegroundColor = filled ? UIColor(ShellTheme.onGold) : UIColor(ShellTheme.ink)
        config.titleTextAttributesTransformer = UIConfigurationTextAttributesTransformer { attributes in
            var attributes = attributes
            attributes.font = UIFontMetrics(forTextStyle: .body).scaledFont(for: .systemFont(ofSize: 17, weight: filled ? .semibold : .regular))
            return attributes
        }
        button.configuration = config
    }

    private func edited() {
        guard field.markedTextRange == nil else { updateCounter(); return }
        let value = field.text ?? ""
        let limited = ShellWiiUKeyboard.limited(value, to: request.maxLength, kind: request.kind)
        if limited != value { field.text = limited }
        updateCounter()
    }

    private func updateCounter() {
        let count = (field.text ?? "").utf16.count
        if request.maxLength > 0 {
            counter.text = "\(count)/\(request.maxLength)"
            counter.accessibilityLabel = String(format: WKL("Caratteri: %1$lld su %2$lld"), Int64(count), Int64(request.maxLength))
        } else {
            counter.text = "\(count)"
            counter.accessibilityLabel = String(format: WKL("Caratteri: %lld"), Int64(count))
        }
        counter.textColor = request.maxLength > 0 && count >= request.maxLength ? UIColor(ShellTheme.gold) : UIColor(ShellTheme.muted)
    }

    func textFieldShouldReturn(_ textField: UITextField) -> Bool {
        confirm()
        return false
    }

    @objc private func escapePressed() {
        if field.markedTextRange != nil { field.unmarkText(); return }
        cancel()
    }

    func confirm() {
        field.unmarkText()
        end(ShellWiiUKeyboard.limited(field.text ?? "", to: request.maxLength, kind: request.kind))
    }

    func cancel() { end(nil) }

#if NW_TOOLS_DEV_IMPORT
    func type(_ text: String?) {
        if let text { field.insertText(text) } else { field.text = "" }
        field.sendActions(for: .editingChanged)
    }
#endif

    private func end(_ text: String?) {
        guard let finish else { return }
        self.finish = nil
        field.resignFirstResponder()
        finish(text)
        dismiss(animated: true)
    }

    func dismissQuietly() {
        finish = nil
        field.resignFirstResponder()
        if presentingViewController != nil { dismiss(animated: false) }
    }
}
