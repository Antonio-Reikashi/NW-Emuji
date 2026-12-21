// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWOfficialTouchSurface.h"
#import "NWOfficialTextLimit.h"
#import "NWOfficialSystemPanel.h"
#include "NWOfficialInputMapping.h"
#include "NWOfficialTouchForce.h"
#include "NWOfficialConfig.h"
#include "NWOfficialVitaInternal.h"
#include <algorithm>

@interface NWOfficialContact : NSObject
@property(nonatomic) uint8_t identifier;
@property(nonatomic) BOOL rear;
@property(nonatomic) BOOL inside;
@property(nonatomic) float x, y, pressure;
@end
@implementation NWOfficialContact
@end

static std::u16string NWOfficialUTF16(NSString *string) {
    std::u16string result(string.length, u'\0');
    if (!result.empty()) [string getCharacters:reinterpret_cast<unichar *>(result.data()) range:NSMakeRange(0, string.length)];
    return result;
}
static NSString *NWOfficialString(const std::u16string &text) {
    return [NSString stringWithCharacters:reinterpret_cast<const unichar *>(text.data()) length:text.size()];
}

@interface NWOfficialTouchSurface () <UITextFieldDelegate>
@end

@implementation NWOfficialTouchSurface {
    NWOfficialVita *_host;
    NSMapTable<UITouch *, NWOfficialContact *> *_contacts;
    uint8_t _nextIdentifier;
    NSInteger _touchMode;
    UITextField *_textField;
    NSTimer *_textEntryTimer;
    BOOL _textEntryActive;
    uint32_t _textEntryLimit;
    NWOfficialSystemPanel *_systemPanel;
}
- (instancetype)initWithFrame:(CGRect)frame host:(NWOfficialVita *)host {
    if ((self = [super initWithFrame:frame])) {
        _host = host;
        _viewportRect = CGRectNull;
        _contacts = [NSMapTable strongToStrongObjectsMapTable];
        self.multipleTouchEnabled = YES;
        self.backgroundColor = UIColor.clearColor;
        self.opaque = NO;
        self.accessibilityIdentifier = @"official-vita-touch-surface";
        _textField = [[UITextField alloc] initWithFrame:CGRectMake(0, 0, 1, 1)];
        _textField.alpha = 0.02;
        _textField.delegate = self;
        _textField.autocorrectionType = UITextAutocorrectionTypeNo;
        _textField.spellCheckingType = UITextSpellCheckingTypeNo;
        _textField.autocapitalizationType = UITextAutocapitalizationTypeNone;
        _textField.returnKeyType = UIReturnKeyDone;
        _textField.accessibilityIdentifier = @"official-vita-text-entry";
        [_textField addTarget:self action:@selector(textEntryEdited:) forControlEvents:UIControlEventEditingChanged];
        [self addSubview:_textField];
        _systemPanel = [[NWOfficialSystemPanel alloc] initWithFrame:self.bounds host:host];
        _systemPanel.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
        [self addSubview:_systemPanel];
    }
    return self;
}
- (void)setViewportRect:(CGRect)viewportRect {
    _viewportRect = viewportRect;
    _systemPanel.viewportRect = viewportRect;
}
- (void)startTextEntryPolling {
    if (_textEntryTimer || !_host) return;
    __weak NWOfficialTouchSurface *weakSelf = self;
    _textEntryTimer = [NSTimer scheduledTimerWithTimeInterval:0.05 repeats:YES block:^(NSTimer *) {
        [weakSelf pollTextEntry];
        [weakSelf refreshSystemPanel];
    }];
}
- (void)stopTextEntryPolling {
    [_textEntryTimer invalidate];
    _textEntryTimer = nil;
    [self endTextEntry];
}
- (void)refreshSystemPanel {
    [_systemPanel refresh];
}
- (void)endTextEntry {
    if (!_textEntryActive) return;
    _textEntryActive = NO;
    if (_textField.isFirstResponder) [_textField resignFirstResponder];
    _textField.text = @"";
}
- (void)pollTextEntry {
    nwvita::official::TextEntryState state;
    if (!_host || !nwvita::official::text_entry_state(_host, state) || !state.active) {
        [self endTextEntry];
        return;
    }
    _textEntryLimit = state.max_length;
    NSString *guestText = NWOfficialString(state.text);
    if (!_textEntryActive) {
        _textEntryActive = YES;
        _textField.text = guestText;
        _textField.keyboardType = UIKeyboardTypeDefault;
        if (self.window) [_textField becomeFirstResponder];
        return;
    }
    if (!_textField.markedTextRange && ![_textField.text isEqualToString:guestText]
        && (!_textField.isFirstResponder || !_textField.text.length))
        _textField.text = guestText;
}
- (void)textEntryEdited:(UITextField *)field {
    if (!_textEntryActive || !_host || field.markedTextRange) return;
    NSString *text = field.text ?: @"";
    if (_textEntryLimit && text.length > _textEntryLimit) {
        text = NWOfficialLimitedText(text, _textEntryLimit);
        field.text = text;
    }
    nwvita::official::text_entry_replace(_host, NWOfficialUTF16(text));
}
- (BOOL)textFieldShouldReturn:(UITextField *)field {
    if (_textEntryActive && _host) {
        [field unmarkText];
        [self textEntryEdited:field];
        nwvita::official::text_entry_submit(_host);
    }
    [field resignFirstResponder];
    return NO;
}
- (void)reopenKeyboardIfTextEntry {
    __weak NWOfficialTouchSurface *weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), dispatch_get_main_queue(), ^{
        NWOfficialTouchSurface *strongSelf = weakSelf;
        if (!strongSelf) return;
        [strongSelf pollTextEntry];
        if (strongSelf->_textEntryActive && strongSelf.window && !strongSelf->_textField.isFirstResponder)
            [strongSelf->_textField becomeFirstResponder];
    });
}
- (void)setTouchMode:(NSInteger)mode {
    if (_touchMode==mode) return;
    [self cancelAllTouches];_touchMode=mode;self.userInteractionEnabled=mode!=3;
}
- (CGRect)effectiveViewport {
    if (!CGRectIsNull(_viewportRect)) return _viewportRect;
    const CGFloat scale = std::min(self.bounds.size.width / 960.0, self.bounds.size.height / 544.0);
    const CGSize size = CGSizeMake(960 * scale, 544 * scale);
    return CGRectMake(CGRectGetMidX(self.bounds) - size.width / 2, CGRectGetMidY(self.bounds) - size.height / 2, size.width, size.height);
}
- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
    return [super pointInside:point withEvent:event] && CGRectContainsPoint(self.effectiveViewport, point);
}
- (void)updateContact:(NWOfficialContact *)contact touch:(UITouch *)touch {
    const CGPoint point = [touch locationInView:self];
    const CGRect viewport = self.effectiveViewport;
    float x = 0, y = 0;
    contact.inside = nwvita::official::viewport_point(point.x, point.y, viewport.origin.x,
        viewport.origin.y, viewport.size.width, viewport.size.height, x, y);
    contact.x = x; contact.y = y;
    contact.pressure = nwvita::official::touch_pressure(touch.force, touch.maximumPossibleForce);
}
- (void)submitTouches {
    if (!_host) return;
    NWOfficialTouchInput input{}; input.struct_size = sizeof(input);
    for (NWOfficialContact *contact in _contacts.objectEnumerator) {
        if (!contact.inside) continue;
        uint32_t &count = contact.rear ? input.rear_count : input.front_count;
        NWOfficialTouchPoint *panel = contact.rear ? input.rear : input.front;
        if (count < 8) panel[count++] = {contact.identifier, contact.x, contact.y, contact.pressure};
    }
    NWOfficialVitaSubmitTouch(_host, &input);
}
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    for (UITouch *touch in touches) {
        size_t panelCount = 0;
        const BOOL rear=_rearPanelForNewTouches || _touchMode==1 || (_touchMode==2 && [touch locationInView:self].x<CGRectGetMidX(self.bounds));
        bool used[128]{};
        for (NWOfficialContact *existing in _contacts.objectEnumerator) {
            used[existing.identifier] = true;
            if (existing.rear == rear) ++panelCount;
        }
        if (panelCount >= 8) continue;
        NWOfficialContact *contact = [[NWOfficialContact alloc] init];
        contact.rear = rear;
        [self updateContact:contact touch:touch];
        if (!contact.inside) continue;
        while (used[_nextIdentifier]) _nextIdentifier = (_nextIdentifier + 1) % 128;
        contact.identifier = _nextIdentifier;
        _nextIdentifier = (_nextIdentifier + 1) % 128;
        [_contacts setObject:contact forKey:touch];
    }
    [self submitTouches];
    if (_textEntryActive) [self reopenKeyboardIfTextEntry];
}
- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    for (UITouch *touch in touches) {
        NWOfficialContact *contact = [_contacts objectForKey:touch];
        if (contact) [self updateContact:contact touch:touch];
    }
    [self submitTouches];
}
- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    for (UITouch *touch in touches) [_contacts removeObjectForKey:touch];
    [self submitTouches];
}
- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
    [self touchesEnded:touches withEvent:event];
}
- (void)cancelAllTouches {
    [_contacts removeAllObjects];
    [self submitTouches];
}
- (void)invalidate {
    [_systemPanel invalidate];
    [self stopTextEntryPolling];
    [self cancelAllTouches];
    _host = nullptr;
}
- (void)didMoveToWindow {
    [super didMoveToWindow];
    if (!self.window) {
        [self cancelAllTouches];
        [self stopTextEntryPolling];
    } else {
        [self startTextEntryPolling];
    }
}
@end
