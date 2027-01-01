// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWOfficialSystemPanel.h"
#import <QuartzCore/QuartzCore.h>
#include "NWOfficialSystemUI.h"
#include "NWOfficialVitaInternal.h"
#include <algorithm>
#include <deque>

namespace {
constexpr uint32_t pad_up = 0x10, pad_right = 0x20, pad_down = 0x40, pad_left = 0x80;
constexpr uint32_t pad_circle = 0x2000, pad_cross = 0x4000;
constexpr NSTimeInterval trophy_seconds = 4.0, shader_seconds = 2.5;

NSString *NWText(const std::string &text) {
    return [[NSString alloc] initWithBytes:text.data() length:text.size() encoding:NSUTF8StringEncoding] ?: @"";
}
NSString *NWText16(const std::u16string &text) {
    return [NSString stringWithCharacters:reinterpret_cast<const unichar *>(text.data()) length:text.size()];
}
UIImage *NWImage(const std::vector<uint8_t> &bytes) {
    if (bytes.empty()) return nil;
    return [UIImage imageWithData:[NSData dataWithBytes:bytes.data() length:bytes.size()]];
}
NSString *NWDate(const nwvita::official::SystemDialogSlot &slot) {
    if (!slot.dated) return nil;
    NSDateComponents *parts = [[NSDateComponents alloc] init];
    parts.year = slot.year; parts.month = slot.month; parts.day = slot.day;
    parts.hour = slot.hour; parts.minute = slot.minute;
    NSDate *date = [[NSCalendar calendarWithIdentifier:NSCalendarIdentifierGregorian] dateFromComponents:parts];
    if (!date) return nil;
    return [NSDateFormatter localizedStringFromDate:date dateStyle:NSDateFormatterMediumStyle timeStyle:NSDateFormatterShortStyle];
}
}

@interface NWOfficialPanelChoice : UIButton
@property(nonatomic) NSInteger slot;
@property(nonatomic) NSInteger answer;
@end
@implementation NWOfficialPanelChoice
@end

@implementation NWOfficialSystemPanel {
    NWOfficialVita *_host;
    UIView *_shade;
    UIView *_card;
    UILabel *_titleLabel, *_messageLabel, *_textLabel;
    UIProgressView *_progress;
    UIScrollView *_list;
    UIStackView *_rows, *_buttonRow;
    NSMutableArray<NWOfficialPanelChoice *> *_choices;
    NSInteger _focus;
    uint64_t _identity;
    BOOL _circleConfirms, _cancelable;
    nwvita::official::SystemDialogKind _kind;
    UIView *_trophy;
    UIImageView *_trophyIcon, *_trophyGrade;
    UILabel *_trophyHeadline, *_trophyName;
    NSDate *_trophyUntil;
    UILabel *_stats;
    CAShapeLayer *_history;
    UILabel *_shaderNotice;
    NSDate *_shaderUntil;
    uint32_t _shadersSeen;
    uint64_t _framesSeen;
    NSDate *_framesSince;
    std::deque<double> _rates;
}

- (instancetype)initWithFrame:(CGRect)frame host:(NWOfficialVita *)host {
    if ((self = [super initWithFrame:frame])) {
        _host = host;
        _viewportRect = CGRectNull;
        _choices = [NSMutableArray array];
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.userInteractionEnabled = NO;
        self.accessibilityIdentifier = @"official-vita-system-panel";
        [self buildDialog];
        [self buildTrophy];
        [self buildStatistics];
    }
    return self;
}

- (BOOL)showingDialog {
    return !_shade.hidden;
}

- (CGFloat)unit {
    const CGRect viewport = self.effectiveViewport;
    return std::max<CGFloat>(viewport.size.height / 544.0, 0.5);
}

- (CGRect)effectiveViewport {
    if (!CGRectIsNull(_viewportRect)) return _viewportRect;
    const CGFloat scale = std::min(self.bounds.size.width / 960.0, self.bounds.size.height / 544.0);
    const CGSize size = CGSizeMake(960 * scale, 544 * scale);
    return CGRectMake(CGRectGetMidX(self.bounds) - size.width / 2, CGRectGetMidY(self.bounds) - size.height / 2, size.width, size.height);
}

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
    return !_shade.hidden && CGRectContainsPoint(_shade.frame, point);
}

#pragma mark - Dialog

- (UILabel *)label {
    UILabel *label = [[UILabel alloc] init];
    label.numberOfLines = 0;
    label.textColor = UIColor.whiteColor;
    label.textAlignment = NSTextAlignmentCenter;
    label.adjustsFontForContentSizeCategory = NO;
    return label;
}

- (void)buildDialog {
    _shade = [[UIView alloc] init];
    _shade.backgroundColor = [UIColor colorWithWhite:0 alpha:0.45];
    _shade.hidden = YES;
    [self addSubview:_shade];
    _card = [[UIView alloc] init];
    _card.backgroundColor = [UIColor colorWithRed:0.11 green:0.12 blue:0.14 alpha:0.96];
    _card.layer.borderColor = [UIColor colorWithWhite:1 alpha:0.12].CGColor;
    _card.layer.borderWidth = 1;
    [_shade addSubview:_card];
    _titleLabel = [self label];
    _messageLabel = [self label];
    _textLabel = [self label];
    _textLabel.textAlignment = NSTextAlignmentNatural;
    _textLabel.backgroundColor = [UIColor colorWithWhite:1 alpha:0.08];
    _progress = [[UIProgressView alloc] initWithProgressViewStyle:UIProgressViewStyleDefault];
    _progress.progressTintColor = [UIColor colorWithRed:0.55 green:0.75 blue:0.95 alpha:1];
    _list = [[UIScrollView alloc] init];
    _list.showsHorizontalScrollIndicator = NO;
    _rows = [[UIStackView alloc] init];
    _rows.axis = UILayoutConstraintAxisVertical;
    [_list addSubview:_rows];
    _buttonRow = [[UIStackView alloc] init];
    _buttonRow.axis = UILayoutConstraintAxisHorizontal;
    _buttonRow.distribution = UIStackViewDistributionFillEqually;
    for (UIView *view in @[ _titleLabel, _messageLabel, _textLabel, _progress, _list, _buttonRow ]) [_card addSubview:view];
}

- (NWOfficialPanelChoice *)choiceWithTitle:(NSString *)title answer:(NSInteger)answer {
    NWOfficialPanelChoice *choice = [NWOfficialPanelChoice buttonWithType:UIButtonTypeCustom];
    choice.slot = -1;
    choice.answer = answer;
    [choice setTitle:title forState:UIControlStateNormal];
    [choice setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    choice.titleLabel.adjustsFontSizeToFitWidth = YES;
    choice.titleLabel.minimumScaleFactor = 0.6;
    choice.backgroundColor = [UIColor colorWithWhite:1 alpha:0.10];
    [choice addTarget:self action:@selector(chosen:) forControlEvents:UIControlEventTouchUpInside];
    return choice;
}

- (NWOfficialPanelChoice *)rowForSlot:(const nwvita::official::SystemDialogSlot &)slot interactive:(BOOL)interactive {
    NWOfficialPanelChoice *row = [NWOfficialPanelChoice buttonWithType:UIButtonTypeCustom];
    row.slot = static_cast<NSInteger>(slot.index);
    row.answer = -1;
    row.userInteractionEnabled = interactive;
    row.backgroundColor = [UIColor colorWithWhite:1 alpha:interactive ? 0.06 : 0.0];
    UIImageView *icon = [[UIImageView alloc] initWithImage:NWImage(slot.icon)];
    icon.contentMode = UIViewContentModeScaleAspectFit;
    icon.tag = 1;
    UILabel *text = [[UILabel alloc] init];
    text.numberOfLines = 3;
    text.tag = 2;
    NSMutableAttributedString *body = [[NSMutableAttributedString alloc] init];
    const CGFloat unit = self.unit;
    [body appendAttributedString:[[NSAttributedString alloc] initWithString:NWText(slot.title) attributes:@{
        NSFontAttributeName : [UIFont systemFontOfSize:17 * unit weight:UIFontWeightSemibold],
        NSForegroundColorAttributeName : UIColor.whiteColor }]];
    NSMutableArray<NSString *> *lines = [NSMutableArray array];
    if (!slot.subtitle.empty()) [lines addObject:NWText(slot.subtitle)];
    if (NSString *date = NWDate(slot)) [lines addObject:date];
    if (lines.count) {
        [body appendAttributedString:[[NSAttributedString alloc] initWithString:[@"\n" stringByAppendingString:[lines componentsJoinedByString:@"\n"]] attributes:@{
            NSFontAttributeName : [UIFont systemFontOfSize:13 * unit],
            NSForegroundColorAttributeName : [UIColor colorWithWhite:1 alpha:0.7] }]];
    }
    text.attributedText = body;
    [row addSubview:icon];
    [row addSubview:text];
    [row addTarget:self action:@selector(chosen:) forControlEvents:UIControlEventTouchUpInside];
    NSLayoutConstraint *height = [row.heightAnchor constraintEqualToConstant:64 * unit];
    height.identifier = @"nw-row-height";
    height.active = YES;
    return row;
}

- (void)rebuild:(const nwvita::official::SystemDialog &)dialog {
    using nwvita::official::SystemDialogKind;
    _identity = dialog.identity;
    _kind = dialog.kind;
    _circleConfirms = dialog.circle_confirms;
    _cancelable = dialog.cancelable;
    [_choices removeAllObjects];
    for (UIView *view in _rows.arrangedSubviews) [view removeFromSuperview];
    for (UIView *view in _buttonRow.arrangedSubviews) [view removeFromSuperview];
    _titleLabel.text = NWText(dialog.title);
    _messageLabel.text = NWText(dialog.message);
    _textLabel.hidden = dialog.kind != SystemDialogKind::text;
    _list.hidden = dialog.slots.empty();
    const BOOL list = dialog.kind == SystemDialogKind::save_list;
    for (const auto &slot : dialog.slots) {
        NWOfficialPanelChoice *row = [self rowForSlot:slot interactive:list];
        [_rows addArrangedSubview:row];
        if (list) [_choices addObject:row];
    }
    for (size_t i = 0; i < dialog.buttons.size(); ++i) {
        NWOfficialPanelChoice *button = [self choiceWithTitle:NWText(dialog.buttons[i]) answer:static_cast<NSInteger>(i)];
        [_buttonRow addArrangedSubview:button];
        [_choices addObject:button];
    }
    if (dialog.cancelable && (list || dialog.kind == SystemDialogKind::text)) {
        NWOfficialPanelChoice *button = [self choiceWithTitle:NWText(dialog.cancel_label) answer:-2];
        [_buttonRow addArrangedSubview:button];
        [_choices addObject:button];
    }
    _buttonRow.hidden = _buttonRow.arrangedSubviews.count == 0;
    _focus = 0;
    [self setNeedsLayout];
}

- (void)update:(const nwvita::official::SystemDialog &)dialog {
    _progress.hidden = !dialog.progress;
    [_progress setProgress:dialog.percent / 100.0f animated:NO];
    if (dialog.kind == nwvita::official::SystemDialogKind::text) {
        nwvita::official::TextEntryState entry;
        NSString *text = nwvita::official::text_entry_state(_host, entry) ? NWText16(entry.text) : @"";
        _textLabel.text = [@" " stringByAppendingString:text];
    }
    for (NSInteger i = 0; i < static_cast<NSInteger>(_choices.count); ++i) {
        CALayer *layer = _choices[i].layer;
        layer.borderWidth = i == _focus ? 2 : 0;
        layer.borderColor = [UIColor colorWithRed:0.55 green:0.75 blue:0.95 alpha:1].CGColor;
    }
}

- (void)layoutDialog {
    const CGRect viewport = self.effectiveViewport;
    const CGFloat unit = self.unit, pad = 18 * unit;
    _shade.frame = viewport;
    const CGFloat width = std::min<CGFloat>(viewport.size.width * 0.72, 640 * unit);
    const CGFloat inner = width - 2 * pad;
    _card.layer.cornerRadius = 14 * unit;
    _titleLabel.font = [UIFont systemFontOfSize:19 * unit weight:UIFontWeightSemibold];
    _messageLabel.font = [UIFont systemFontOfSize:17 * unit];
    _textLabel.font = [UIFont systemFontOfSize:17 * unit];
    CGFloat y = pad;
    const auto place = [&](UIView *view, CGFloat height) {
        if (view.hidden || height <= 0) return;
        view.frame = CGRectMake(pad, y, inner, height);
        y += height + 12 * unit;
    };
    const CGFloat titleHeight = _titleLabel.text.length ? [_titleLabel sizeThatFits:CGSizeMake(inner, CGFLOAT_MAX)].height : 0;
    _titleLabel.hidden = titleHeight == 0;
    place(_titleLabel, titleHeight);
    const CGFloat messageHeight = _messageLabel.text.length ? [_messageLabel sizeThatFits:CGSizeMake(inner, CGFLOAT_MAX)].height : 0;
    _messageLabel.hidden = messageHeight == 0;
    place(_messageLabel, messageHeight);
    place(_textLabel, 34 * unit);
    const CGFloat rowHeight = 64 * unit;
    for (UIView *row in _rows.arrangedSubviews) {
        UIView *icon = [row viewWithTag:1], *text = [row viewWithTag:2];
        icon.frame = CGRectMake(6 * unit, 6 * unit, (rowHeight - 12 * unit) * 320.0 / 176.0, rowHeight - 12 * unit);
        text.frame = CGRectMake(CGRectGetMaxX(icon.frame) + 10 * unit, 0, inner - CGRectGetMaxX(icon.frame) - 16 * unit, rowHeight);
        for (NSLayoutConstraint *constraint in row.constraints)
            if ([constraint.identifier isEqualToString:@"nw-row-height"]) constraint.constant = rowHeight;
    }
    _rows.spacing = 4 * unit;
    const CGFloat rowsHeight = _rows.arrangedSubviews.count * (rowHeight + _rows.spacing);
    _rows.frame = CGRectMake(0, 0, inner, rowsHeight);
    const CGFloat listHeight = std::min<CGFloat>(rowsHeight, viewport.size.height * 0.5);
    place(_list, _list.hidden ? 0 : listHeight);
    _list.contentSize = CGSizeMake(inner, rowsHeight);
    place(_progress, 6 * unit);
    _buttonRow.spacing = 10 * unit;
    for (UIView *button in _buttonRow.arrangedSubviews) {
        button.layer.cornerRadius = 8 * unit;
        ((UIButton *)button).titleLabel.font = [UIFont systemFontOfSize:17 * unit weight:UIFontWeightMedium];
    }
    place(_buttonRow, _buttonRow.hidden ? 0 : 40 * unit);
    const CGFloat height = std::min<CGFloat>(y - 12 * unit + pad, viewport.size.height - 2 * pad);
    _card.frame = CGRectMake((viewport.size.width - width) / 2, (viewport.size.height - height) / 2, width, height);
}

- (void)chosen:(NWOfficialPanelChoice *)choice {
    const NSUInteger index = [_choices indexOfObject:choice];
    if (index != NSNotFound) _focus = static_cast<NSInteger>(index);
    [self activate:choice];
}

- (void)activate:(NWOfficialPanelChoice *)choice {
    if (!_host) return;
    if (choice.slot >= 0 && choice.answer == -1)
        nwvita::official::choose_system_dialog_slot(_host, _identity, static_cast<size_t>(choice.slot));
    else if (choice.answer == -2)
        nwvita::official::cancel_system_dialog(_host, _identity);
    else if (choice.answer >= 0)
        nwvita::official::answer_system_dialog(_host, _identity, static_cast<size_t>(choice.answer));
    [self refresh];
}

- (void)navigate:(uint32_t)pressed {
    if (!pressed || !_choices.count) {
        if (pressed & (_circleConfirms ? pad_cross : pad_circle))
            if (_cancelable && _host) nwvita::official::cancel_system_dialog(_host, _identity);
        return;
    }
    const NSInteger count = static_cast<NSInteger>(_choices.count);
    if (pressed & (pad_up | pad_left)) _focus = (_focus + count - 1) % count;
    if (pressed & (pad_down | pad_right)) _focus = (_focus + 1) % count;
    NWOfficialPanelChoice *focused = _choices[std::clamp<NSInteger>(_focus, 0, count - 1)];
    if (focused.slot >= 0 && focused.answer == -1)
        [_list scrollRectToVisible:[_list convertRect:focused.bounds fromView:focused] animated:NO];
    if (pressed & (_circleConfirms ? pad_circle : pad_cross)) {
        [self activate:focused];
        return;
    }
    if ((pressed & (_circleConfirms ? pad_cross : pad_circle)) && _cancelable && _host)
        nwvita::official::cancel_system_dialog(_host, _identity);
}

- (void)refreshDialog {
    nwvita::official::SystemDialog dialog;
    const bool open = _host && nwvita::official::system_dialog(_host, dialog);
    if (!open) {
        if (!_shade.hidden) {
            _shade.hidden = YES;
            _identity = 0;
            nwvita::official::set_system_dialog_input(_host, false);
        }
        return;
    }
    if (_shade.hidden || dialog.identity != _identity) {
        [self rebuild:dialog];
        _shade.hidden = NO;
        [self layoutDialog];
    }
    nwvita::official::set_system_dialog_input(_host, true);
    [self update:dialog];
    [self navigate:nwvita::official::take_system_dialog_buttons(_host)];
}

#pragma mark - Trophy notices

- (void)buildTrophy {
    _trophy = [[UIView alloc] init];
    _trophy.backgroundColor = [UIColor colorWithRed:0.11 green:0.12 blue:0.14 alpha:0.92];
    _trophy.hidden = YES;
    _trophyIcon = [[UIImageView alloc] init];
    _trophyIcon.contentMode = UIViewContentModeScaleAspectFit;
    _trophyGrade = [[UIImageView alloc] init];
    _trophyGrade.contentMode = UIViewContentModeScaleAspectFit;
    _trophyHeadline = [self label];
    _trophyHeadline.textAlignment = NSTextAlignmentNatural;
    _trophyHeadline.textColor = [UIColor colorWithWhite:1 alpha:0.75];
    _trophyName = [self label];
    _trophyName.textAlignment = NSTextAlignmentNatural;
    _trophyName.numberOfLines = 2;
    for (UIView *view in @[ _trophyIcon, _trophyGrade, _trophyHeadline, _trophyName ]) [_trophy addSubview:view];
    [self addSubview:_trophy];
}

- (void)refreshTrophy {
    if (!_trophy.hidden && _trophyUntil && _trophyUntil.timeIntervalSinceNow > 0) return;
    nwvita::official::TrophyNotice notice;
    if (!_host || !nwvita::official::next_trophy_notice(_host, notice)) {
        _trophy.hidden = YES;
        return;
    }
    _trophyIcon.image = NWImage(notice.icon);
    _trophyGrade.image = NWImage(notice.grade_icon);
    _trophyHeadline.text = NWText(notice.headline);
    _trophyName.text = NWText(notice.name);
    _trophyUntil = [NSDate dateWithTimeIntervalSinceNow:trophy_seconds];
    const CGRect viewport = self.effectiveViewport;
    const CGFloat unit = self.unit, height = 64 * unit, width = 330 * unit;
    _trophy.frame = CGRectMake(CGRectGetMaxX(viewport) - width - 12 * unit, CGRectGetMinY(viewport) + 12 * unit, width, height);
    _trophy.layer.cornerRadius = 10 * unit;
    _trophyIcon.frame = CGRectMake(8 * unit, 8 * unit, height - 16 * unit, height - 16 * unit);
    _trophyGrade.frame = CGRectMake(width - 30 * unit, (height - 20 * unit) / 2, 20 * unit, 20 * unit);
    const CGFloat textX = CGRectGetMaxX(_trophyIcon.frame) + 10 * unit, textW = width - textX - 38 * unit;
    _trophyHeadline.font = [UIFont systemFontOfSize:12 * unit];
    _trophyName.font = [UIFont systemFontOfSize:15 * unit weight:UIFontWeightSemibold];
    _trophyHeadline.frame = CGRectMake(textX, 8 * unit, textW, 16 * unit);
    _trophyName.frame = CGRectMake(textX, 24 * unit, textW, height - 30 * unit);
    _trophy.hidden = NO;
}

#pragma mark - Statistics

- (void)buildStatistics {
    _stats = [[UILabel alloc] init];
    _stats.numberOfLines = 0;
    _stats.textColor = UIColor.whiteColor;
    _stats.backgroundColor = [UIColor colorWithWhite:0 alpha:0.55];
    _stats.hidden = YES;
    _history = [CAShapeLayer layer];
    _history.fillColor = UIColor.clearColor.CGColor;
    _history.strokeColor = [UIColor colorWithRed:0.55 green:0.85 blue:0.55 alpha:1].CGColor;
    _history.lineWidth = 1.5;
    [_stats.layer addSublayer:_history];
    _shaderNotice = [[UILabel alloc] init];
    _shaderNotice.textColor = UIColor.whiteColor;
    _shaderNotice.backgroundColor = [UIColor colorWithWhite:0 alpha:0.55];
    _shaderNotice.hidden = YES;
    [self addSubview:_stats];
    [self addSubview:_shaderNotice];
}

- (CGRect)corner:(int)position size:(CGSize)size margin:(CGFloat)margin {
    const CGRect viewport = self.effectiveViewport;
    CGFloat x = CGRectGetMinX(viewport) + margin;
    if (position % 3 == 1) x = CGRectGetMidX(viewport) - size.width / 2;
    if (position % 3 == 2) x = CGRectGetMaxX(viewport) - size.width - margin;
    const CGFloat y = position < 3 ? CGRectGetMinY(viewport) + margin : CGRectGetMaxY(viewport) - size.height - margin;
    return CGRectMake(x, y, size.width, size.height);
}

- (void)refreshStatistics {
    nwvita::official::StatisticsSettings settings;
    if (!_host || !nwvita::official::statistics_settings(_host, settings)) {
        _stats.hidden = _shaderNotice.hidden = YES;
        _framesSince = nil;
        _rates.clear();
        return;
    }
    const CGFloat unit = self.unit;
    NSDate *now = [NSDate date];
    if (!_framesSince || settings.guest_frames < _framesSeen) {
        _framesSince = now;
        _framesSeen = settings.guest_frames;
    } else if ([now timeIntervalSinceDate:_framesSince] >= 1.0) {
        _rates.push_back((settings.guest_frames - _framesSeen) / [now timeIntervalSinceDate:_framesSince]);
        if (_rates.size() > 20) _rates.pop_front();
        _framesSince = now;
        _framesSeen = settings.guest_frames;
    }
    _stats.hidden = !settings.frames || _rates.empty();
    if (!_stats.hidden) {
        const double fps = _rates.back();
        double sum = 0, low = _rates.front(), high = _rates.front();
        for (const double rate : _rates) { sum += rate; low = std::min(low, rate); high = std::max(high, rate); }
        NSMutableArray<NSString *> *lines = [NSMutableArray arrayWithObject:[NSString stringWithFormat:@" FPS %.0f ", fps]];
        if (settings.detail >= 1) [lines addObject:[NSString stringWithFormat:@" %.1f ms ", fps > 0 ? 1000.0 / fps : 0.0]];
        if (settings.detail >= 2) [lines addObject:[NSString stringWithFormat:@" %.0f / %.0f / %.0f ", sum / _rates.size(), low, high]];
        _stats.font = [UIFont monospacedDigitSystemFontOfSize:13 * unit weight:UIFontWeightMedium];
        _stats.text = [[lines componentsJoinedByString:@"\n"] stringByAppendingString:settings.detail >= 3 ? @"\n\n" : @""];
        CGSize size = [_stats sizeThatFits:CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX)];
        size.width = std::max<CGFloat>(size.width, settings.detail >= 3 ? 120 * unit : 0);
        _stats.frame = [self corner:settings.position size:size margin:8 * unit];
        UIBezierPath *path = [UIBezierPath bezierPath];
        if (settings.detail >= 3 && _rates.size() > 1) {
            const CGFloat top = size.height - 26 * unit, h = 22 * unit, step = (size.width - 8 * unit) / 19.0;
            for (size_t i = 0; i < _rates.size(); ++i) {
                const CGPoint point = CGPointMake(4 * unit + i * step, top + h - std::min(_rates[i], 60.0) / 60.0 * h);
                i ? [path addLineToPoint:point] : [path moveToPoint:point];
            }
        }
        _history.path = path.CGPath;
    }
    if (settings.shaders && settings.shaders_compiled > _shadersSeen) {
        _shaderUntil = [NSDate dateWithTimeIntervalSinceNow:shader_seconds];
        _shaderNotice.text = [NSString stringWithFormat:@" %@ (%u) ", NWText(settings.shader_notice), settings.shaders_compiled];
    }
    _shadersSeen = settings.shaders_compiled;
    _shaderNotice.hidden = !settings.shaders || !_shaderUntil || _shaderUntil.timeIntervalSinceNow <= 0;
    if (!_shaderNotice.hidden) {
        _shaderNotice.font = [UIFont systemFontOfSize:13 * unit];
        const int position = settings.frames && settings.position >= 3 ? 1 : 4;
        _shaderNotice.frame = [self corner:position size:[_shaderNotice sizeThatFits:CGSizeMake(CGFLOAT_MAX, CGFLOAT_MAX)] margin:8 * unit];
    }
}

#pragma mark -

- (void)layoutSubviews {
    [super layoutSubviews];
    if (!_shade.hidden) [self layoutDialog];
}

- (void)setViewportRect:(CGRect)viewportRect {
    _viewportRect = viewportRect;
    [self setNeedsLayout];
}

- (void)refresh {
    [self refreshDialog];
    self.userInteractionEnabled = !_shade.hidden;
    [self refreshTrophy];
    [self refreshStatistics];
}

- (void)invalidate {
    if (_host && !_shade.hidden) nwvita::official::set_system_dialog_input(_host, false);
    _shade.hidden = _trophy.hidden = _stats.hidden = _shaderNotice.hidden = YES;
    _host = nullptr;
}
@end
