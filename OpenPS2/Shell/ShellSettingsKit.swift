// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellPage {
    static var background: Color { ShellTheme.paper }
    static var group: Color { ShellTheme.panel }
    static var raised: Color { ShellTheme.segment }
    static var separator: Color { ShellTheme.rim }
    static var text: Color { ShellTheme.ink }
    static var secondary: Color { ShellTheme.muted }
    static var accent: Color { ShellTheme.gold }
    static var positive: Color { ShellTheme.mint }
    static var warning: Color { ShellTheme.rose }
}

struct ShellForm<Content: View>: View {
    @ViewBuilder let content: Content
    var body: some View {
        let _ = ShellINIStore.shared.revision
        Form {
            Group { content }
                .labelStyle(ShellRowLabelStyle())
                .toggleStyle(SwitchToggleStyle(tint: ShellPage.accent))
                .listRowBackground(ShellPage.group)
                .listRowSeparatorTint(ShellPage.separator)
        }
        .shellForm()
    }
}

struct ShellFormStyle: ViewModifier {
    private static let widest: CGFloat = 680
    @State private var width: CGFloat = 0
    func body(content: Content) -> some View {
        content
            .scrollContentBackground(.hidden)
            .safeAreaPadding(.horizontal, max(0, (width - Self.widest) / 2))
            .foregroundStyle(ShellPage.text, ShellPage.secondary, ShellPage.raised)
            .listSectionSpacing(26)
            .tint(ShellPage.accent)
            .environment(\.defaultMinListRowHeight, 48)
            .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { width = $0 }
            .background(ShellPage.background.ignoresSafeArea())
            .toolbarBackground(ShellPage.background, for: .navigationBar)
            .toolbarColorScheme(.dark, for: .navigationBar)
            .environment(\.colorScheme, .dark)
            .preferredColorScheme(.dark)
    }
}

extension View {
    func shellForm() -> some View { modifier(ShellFormStyle()) }
    func shellFootnote() -> some View {
        font(.footnote).foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true)
    }
}

struct ShellSymbol: View {
    let name: String
    init(_ name: String) { self.name = name }
    var body: some View { name.hasPrefix("console.") ? Image(name) : Image(systemName: name) }
}

extension ShellConsole {
    var symbol: String? {
        switch self {
        case .ps2: "console.ps2"
        case .psp: "console.psp"
        case .vita: "console.vita"
        case .n3ds: "console.n3ds"
        case .gc: "console.gc"
        case .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: "console.wii"
        default: rawValue == "nx" ? "console.nx" : nil
        }
    }
}

struct ShellConsoleLabel: View {
    let title: Text
    let symbol: String
    init(_ console: ShellConsole) { title = Text(verbatim: console.title); symbol = console.symbol ?? "gamecontroller" }
    var body: some View { Label { title } icon: { ShellSymbol(symbol) } }
}

struct ShellSwitchLabel<Title: View>: View {
    private let symbol: String
    private let title: Title
    init(symbol: String, @ViewBuilder title: () -> Title) { self.symbol = symbol; self.title = title() }
    @ScaledMetric(relativeTo: .body) private var column: CGFloat = 28
    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 12) {
            ShellSymbol(symbol).foregroundStyle(ShellPage.accent).frame(width: min(column, 44)).accessibilityHidden(true)
            title
        }
    }
}

extension ShellSwitchLabel where Title == Text {
    init(_ key: LocalizedStringKey, symbol: String) { self.init(symbol: symbol) { Text(key) } }
}

extension HorizontalAlignment {
    private enum ShellRowTitle: AlignmentID {
        static func defaultValue(in context: ViewDimensions) -> CGFloat { context[.leading] }
    }
    static let shellRowTitle = HorizontalAlignment(ShellRowTitle.self)
}

struct ShellRowLabelStyle: LabelStyle {
    @ScaledMetric(relativeTo: .body) private var column: CGFloat = 28
    func makeBody(configuration: Configuration) -> some View {
        HStack(alignment: .firstTextBaseline, spacing: 12) {
            configuration.icon
                .foregroundStyle(ShellPage.accent)
                .dynamicTypeSize(...DynamicTypeSize.accessibility1)
                .frame(width: min(column, 44))
                .accessibilityHidden(true)
            configuration.title
                .alignmentGuide(.shellRowTitle) { $0[.leading] }
        }
    }
}

struct ShellUnderTitle: Layout {
    private static let gap: CGFloat = 3

    private func measure(_ width: CGFloat?, _ subviews: Subviews) -> (indent: CGFloat, title: CGSize, value: CGSize) {
        guard let first = subviews.first else { return (0, .zero, .zero) }
        let title = first.dimensions(in: ProposedViewSize(width: width, height: nil))
        let indent = title[explicit: .shellRowTitle] ?? 0
        let value = subviews.dropFirst().first?.sizeThatFits(ProposedViewSize(width: width.map { max(0, $0 - indent) }, height: nil)) ?? .zero
        return (indent, CGSize(width: title.width, height: title.height), value)
    }
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let parts = measure(proposal.width, subviews)
        return CGSize(width: max(parts.title.width, parts.indent + parts.value.width),
                      height: parts.title.height + (parts.value.height > 0 ? Self.gap + parts.value.height : 0))
    }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        guard let first = subviews.first else { return }
        let parts = measure(bounds.width, subviews)
        first.place(at: bounds.origin, proposal: ProposedViewSize(width: bounds.width, height: nil))
        subviews.dropFirst().first?.place(at: CGPoint(x: bounds.minX + parts.indent, y: bounds.minY + parts.title.height + Self.gap),
                                          proposal: ProposedViewSize(width: max(0, bounds.width - parts.indent), height: nil))
    }
}

struct ShellValueRow<Title: View, Value: View, Accessory: View, Note: View>: View {
    private let title: Title
    private let value: Value
    private let accessory: Accessory
    private let note: Note

    init(@ViewBuilder title: () -> Title, @ViewBuilder value: () -> Value, @ViewBuilder accessory: () -> Accessory, @ViewBuilder note: () -> Note) {
        self.title = title()
        self.value = value()
        self.accessory = accessory()
        self.note = note()
    }
    var body: some View {
        ViewThatFits(in: .horizontal) {
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 10) {
                    title.fixedSize()
                    Spacer(minLength: 0)
                    value.foregroundStyle(ShellPage.secondary).lineLimit(1).fixedSize()
                    accessory
                }
                note.frame(minWidth: 0, idealWidth: 0, maxWidth: .infinity, alignment: .leading)
            }
            HStack(spacing: 12) {
                VStack(alignment: .leading, spacing: 3) {
                    ShellUnderTitle {
                        title.multilineTextAlignment(.leading).fixedSize(horizontal: false, vertical: true)
                        value.font(.subheadline).foregroundStyle(ShellPage.secondary)
                            .multilineTextAlignment(.leading).fixedSize(horizontal: false, vertical: true)
                    }
                    note
                }
                .frame(maxWidth: .infinity, alignment: .leading)
                accessory
            }
        }
    }
}

extension ShellValueRow where Note == EmptyView {
    init(@ViewBuilder title: () -> Title, @ViewBuilder value: () -> Value, @ViewBuilder accessory: () -> Accessory) {
        self.init(title: title, value: value, accessory: accessory) { EmptyView() }
    }
}

extension ShellValueRow where Accessory == EmptyView, Note == EmptyView {
    init(@ViewBuilder title: () -> Title, @ViewBuilder value: () -> Value) {
        self.init(title: title, value: value) { EmptyView() } note: { EmptyView() }
    }
}

struct ShellInfoRow<Title: View, Value: View>: View {
    private let title: Title
    private let value: Value

    init(@ViewBuilder value: () -> Value, @ViewBuilder label: () -> Title) {
        title = label()
        self.value = value()
    }
    var body: some View {
        ShellValueRow { title } value: { value }.accessibilityElement(children: .combine)
    }
}

extension ShellInfoRow where Title == Text {
    init(_ title: LocalizedStringKey, @ViewBuilder value: () -> Value) { self.init(value: value) { Text(title) } }
}

extension ShellInfoRow where Title == Text, Value == Text {
    init(_ title: LocalizedStringKey, value: String) { self.init(title) { Text(verbatim: value) } }
}

struct ShellRowArrows: View {
    var body: some View {
        Image(systemName: "chevron.up.chevron.down")
            .font(.footnote.weight(.medium))
            .foregroundStyle(ShellPage.secondary)
            .accessibilityHidden(true)
    }
}

struct ShellPicker<Label: View, Value: Hashable, Content: View, Note: View>: View {
    @Binding private var selection: Value
    private let content: Content
    private let label: Label
    private let note: Note
    @Environment(\.isEnabled) private var enabled

    init(selection: Binding<Value>, @ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label, @ViewBuilder note: () -> Note) {
        _selection = selection
        self.content = content()
        self.label = label()
        self.note = note()
    }
    var body: some View {
        ShellValueRow { label.labelStyle(ShellRowLabelStyle()) } value: { chosen } accessory: { ShellRowArrows() } note: { note }
            .opacity(enabled ? 1 : 0.45)
            .overlay {
                Menu {
                    Picker(selection: $selection) { content } label: { label }
                        .pickerStyle(.inline)
                        .labelsHidden()
                } label: {
                    Color.clear.frame(maxWidth: .infinity, maxHeight: .infinity).contentShape(Rectangle())
                }
                .menuOrder(.fixed)
                .padding(.vertical, -12)
            }
            .accessibilityRepresentation {
                VStack {
                    Picker(selection: $selection) { content } label: { label }.pickerStyle(.menu)
                    note
                }
            }
    }
    private var chosen: some View {
        Group(subviews: content) { choices in
            if let choice = choices.first(where: { $0.containerValues.tag(for: Value.self) == selection }) {
                choice.labelStyle(.titleOnly)
            }
        }
    }
}

extension ShellPicker where Note == EmptyView {
    init(selection: Binding<Value>, @ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) {
        self.init(selection: selection, content: content, label: label) { EmptyView() }
    }
}

extension ShellPicker where Label == Text {
    init(_ title: LocalizedStringKey, selection: Binding<Value>, @ViewBuilder content: () -> Content, @ViewBuilder note: () -> Note) {
        self.init(selection: selection, content: content, label: { Text(title) }, note: note)
    }
}

extension ShellPicker where Label == Text, Note == EmptyView {
    init(_ title: LocalizedStringKey, selection: Binding<Value>, @ViewBuilder content: () -> Content) {
        self.init(selection: selection, content: content) { Text(title) }
    }
}

struct ShellSliderRow: View {
    private let title: Text
    private let value: String
    @Binding private var position: Double
    private let range: ClosedRange<Double>
    private let step: Double
    private let editing: (Bool) -> Void

    init(_ title: Text, value: String, position: Binding<Double>, in range: ClosedRange<Double>, step: Double, editing: @escaping (Bool) -> Void = { _ in }) {
        self.title = title
        self.value = value
        _position = position
        self.range = range
        self.step = step
        self.editing = editing
    }
    init(_ title: LocalizedStringKey, value: String, position: Binding<Double>, in range: ClosedRange<Double>, step: Double, editing: @escaping (Bool) -> Void = { _ in }) {
        self.init(Text(title), value: value, position: position, in: range, step: step, editing: editing)
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            ShellValueRow { title } value: { Text(verbatim: value).monospacedDigit() }
                .accessibilityHidden(true)
            Slider(value: $position, in: range, step: step) { title } onEditingChanged: { editing($0) }
                .labelsHidden()
                .tint(ShellPage.accent)
                .accessibilityValue(Text(verbatim: value))
        }
        .padding(.vertical, 2)
    }
}

struct ShellFieldRow<Field: View>: View {
    private let title: Text
    private let field: Field
    @ScaledMetric(relativeTo: .body) private var least: CGFloat = 120

    init(_ title: Text, @ViewBuilder field: () -> Field) {
        self.title = title
        self.field = field()
    }
    init(_ title: LocalizedStringKey, @ViewBuilder field: () -> Field) { self.init(Text(title), field: field) }
    var body: some View {
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 10) {
                title.fixedSize().accessibilityHidden(true)
                input.multilineTextAlignment(.trailing).frame(minWidth: least, idealWidth: least, maxWidth: .infinity)
            }
            VStack(alignment: .leading, spacing: 3) {
                title.fixedSize(horizontal: false, vertical: true).accessibilityHidden(true)
                input.font(.subheadline)
            }
        }
    }
    private var input: some View { field.accessibilityLabel(title) }
}

struct ShellCaption: View {
    let text: Text
    init(_ key: LocalizedStringKey) { text = Text(key) }
    init(_ text: Text) { self.text = text }
    var body: some View {
        text.font(.footnote).foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true)
    }
}

struct ShellToggleRow: View {
    let title: LocalizedStringKey
    let caption: LocalizedStringKey
    var remark: LocalizedStringKey?
    @Binding var isOn: Bool
    init(_ title: LocalizedStringKey, caption: LocalizedStringKey, remark: LocalizedStringKey? = nil, isOn: Binding<Bool>) {
        self.title = title
        self.caption = caption
        self.remark = remark
        _isOn = isOn
    }
    var body: some View {
        Toggle(isOn: $isOn) {
            VStack(alignment: .leading, spacing: 3) {
                Text(title)
                ShellCaption(caption)
                if let remark { ShellRemark(remark) }
            }
        }
    }
}

struct ShellRemark: View {
    let text: LocalizedStringKey
    init(_ text: LocalizedStringKey) { self.text = text }
    var body: some View { Text(text).font(.caption.weight(.medium)).foregroundStyle(ShellPage.secondary) }
}

struct ShellNote: View {
    enum Kind { case caution, ready }
    let kind: Kind
    let text: Text
    init(_ kind: Kind, _ key: LocalizedStringKey) { self.kind = kind; text = Text(key) }
    init(_ kind: Kind, text: Text) { self.kind = kind; self.text = text }
    private var symbol: String {
        switch kind { case .caution: "exclamationmark.triangle"; case .ready: "checkmark.circle" }
    }
    private var tone: Color {
        switch kind { case .caution: ShellPage.warning; case .ready: ShellPage.positive }
    }
    var body: some View {
        Label { text.foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true) } icon: { Image(systemName: symbol).foregroundStyle(tone) }
            .font(.footnote)
    }
}

struct ShellFootnote: View {
    private let full: String
    private let short: String?
    @State private var open = false
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    init(_ keys: String...) { self.init(text: keys.map { L($0) }.joined(separator: "\n")) }
    init(text: String) {
        full = text
        short = Self.opening(of: text)
    }

    var body: some View {
        if let short {
            Button { withAnimation(reduceMotion ? nil : .easeOut(duration: 0.18)) { open.toggle() } } label: {
                (Text(verbatim: open ? full : short) + Text(verbatim: " ") + Text(open ? "Meno" : "Altro").foregroundStyle(ShellPage.accent).fontWeight(.medium))
                    .multilineTextAlignment(.leading)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .font(.footnote).foregroundStyle(ShellPage.secondary)
            .accessibilityLabel(Text(verbatim: full))
            .accessibilityRemoveTraits(.isButton)
        } else {
            Text(verbatim: full).font(.footnote).foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true)
        }
    }

    private static func weight(_ text: String) -> Int {
        text.unicodeScalars.reduce(0) { $0 + ($1.value >= 0x2E80 && $1.value < 0xFFF0 ? 2 : 1) }
    }
    static func opening(of text: String) -> String? {
        guard weight(text) > 150 else { return nil }
        var opening = ""
        text.enumerateSubstrings(in: text.startIndex..., options: .bySentences) { sentence, _, _, stop in
            opening += sentence ?? ""
            if weight(opening) >= 40 { stop = true }
        }
        let short = opening.trimmingCharacters(in: .whitespacesAndNewlines)
        return weight(text) - weight(short) > 40 ? short : nil
    }
}
