// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NW_WAYFINDER_LAYOUT_H
#define NW_WAYFINDER_LAYOUT_H
#import <UIKit/UIKit.h>
#include <math.h>

typedef struct {
    CGRect viewport;
    CGRect menu;
    CGRect library;
    CGRect study;
} NWWayfinderGameGeometry;

typedef struct {
    CGRect viewport;
    CGRect card;
    CGRect status;
    CGRect resume;
    CGRect retry;
} NWWayfinderStudyGeometry;

static inline CGRect NWWayfinderFit(CGRect area, CGFloat aspect) {
    area.size.width = MAX(0, area.size.width);
    area.size.height = MAX(0, area.size.height);
    if (aspect == 0 && area.size.height > 0) aspect = area.size.width / area.size.height;
    if (!isfinite(aspect) || aspect <= 0) aspect = 4.0 / 3.0;
    CGFloat width = MIN(area.size.width, area.size.height * aspect);
    CGFloat height = width / aspect;
    return CGRectMake(CGRectGetMidX(area) - width / 2, CGRectGetMidY(area) - height / 2, width, height);
}

static inline NWWayfinderGameGeometry NWWayfinderGameLayout(CGSize size, UIEdgeInsets safe, CGFloat aspect, BOOL physicalController) {
    CGRect usable = UIEdgeInsetsInsetRect((CGRect){CGPointZero, size}, safe);
    CGFloat width = MAX(0, usable.size.width), height = MAX(0, usable.size.height);
    BOOL portrait = size.height > size.width;
    NWWayfinderGameGeometry layout = {0};
    if (portrait) {
        CGFloat dock = MIN(72, height * 0.25);
        CGFloat deck = physicalController ? 8 : MIN(340, height * 0.43);
        CGRect area = CGRectMake(usable.origin.x + 12, usable.origin.y + dock, MAX(0, width - 24), MAX(0, height - dock - deck));
        layout.viewport = NWWayfinderFit(area, aspect);
        if (!physicalController) layout.viewport.origin.y = area.origin.y;
        layout.menu = CGRectMake(usable.origin.x + 8, usable.origin.y + 8, 44, 44);
        layout.library = CGRectMake(usable.origin.x + 62, usable.origin.y + 8, 44, 44);
        layout.study = CGRectMake(CGRectGetMaxX(usable) - 64, usable.origin.y + 2, 56, 56);
    } else {
        CGFloat rail = physicalController ? 64 : MIN(168, width * 0.24);
        CGRect area = CGRectMake(usable.origin.x + rail, usable.origin.y + 8, MAX(0, width - rail * 2), MAX(0, height - 16));
        layout.viewport = NWWayfinderFit(area, aspect);
        CGFloat left = usable.origin.x + MAX(0, (rail - 44) / 2);
        CGFloat right = CGRectGetMaxX(usable) - rail + MAX(0, (rail - 56) / 2);
        layout.menu = CGRectMake(left, usable.origin.y + 8, 44, 44);
        layout.library = CGRectMake(left, usable.origin.y + 62, 44, 44);
        layout.study = CGRectMake(right, usable.origin.y + 8, 56, 56);
    }
    return layout;
}

static inline NWWayfinderStudyGeometry NWWayfinderStudyLayout(CGSize size, UIEdgeInsets safe, CGFloat aspect) {
    CGRect usable = UIEdgeInsetsInsetRect((CGRect){CGPointZero, size}, safe);
    CGFloat width = MAX(0, usable.size.width), height = MAX(0, usable.size.height);
    NWWayfinderStudyGeometry layout = {0};
    if (size.height > size.width) {
        CGFloat dock = MIN(72, height * 0.2);
        CGFloat cardMinimum = MIN(260, height * 0.48);
        CGFloat imageHeight = MIN(height * 0.40, MAX(0, height - dock - cardMinimum - 24));
        CGRect area = CGRectMake(usable.origin.x + 12, usable.origin.y + dock, MAX(0, width - 24), imageHeight);
        layout.viewport = NWWayfinderFit(area, aspect);
        layout.viewport.origin.y = area.origin.y;
        CGFloat cardTop = CGRectGetMaxY(layout.viewport) + 12;
        layout.card = CGRectMake(usable.origin.x + 12, cardTop, MAX(0, width - 24), MAX(0, CGRectGetMaxY(usable) - cardTop - 8));
        layout.resume = CGRectMake(CGRectGetMaxX(usable) - 102, usable.origin.y + 8, 94, 44);
        layout.retry = CGRectMake(usable.origin.x + 8, usable.origin.y + 8, 60, 44);
        layout.status = CGRectMake(usable.origin.x + 76, usable.origin.y + 4, MAX(0, width - 186), 60);
    } else {
        CGFloat dock = 56;
        CGFloat cardWidth = MIN(320, MAX(240, width * 0.40));
        cardWidth = MIN(cardWidth, MAX(0, width - dock - 144));
        CGFloat imageWidth = MAX(0, width - dock - cardWidth - 36);
        CGRect area = CGRectMake(usable.origin.x + dock + 8, usable.origin.y + 64, imageWidth, MAX(0, height - 72));
        layout.viewport = NWWayfinderFit(area, aspect);
        layout.card = CGRectMake(CGRectGetMaxX(usable) - cardWidth - 8, usable.origin.y + 8, cardWidth, MAX(0, height - 16));
        layout.resume = CGRectMake(usable.origin.x + 6, usable.origin.y + 8, 44, 44);
        layout.retry = CGRectMake(usable.origin.x + 6, CGRectGetMaxY(usable) - 52, 44, 44);
        layout.status = CGRectMake(usable.origin.x + dock + 8, usable.origin.y + 4, imageWidth, 52);
    }
    return layout;
}
#endif
