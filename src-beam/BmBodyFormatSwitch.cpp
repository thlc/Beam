/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#include <algorithm>
#include <cmath>

#include <Window.h>

#include "BmBodyFormatSwitch.h"
#include "BmMailView.h"

static const char* const kLabels[2] = {"Plain text", "HTML"};
static const float kLabelPadding = 8.0f;
static const float kRadius = 3.0f;

BmBodyFormatSwitch::BmBodyFormatSwitch(BView* mailView)
	: inherited(BRect(0, 0, 0, 0), "BodyFormatSwitch", B_FOLLOW_LEFT | B_FOLLOW_BOTTOM,
		  B_WILL_DRAW),
	  mMailView(mailView),
	  mHtml(false)
{
	SetViewUIColor(B_PANEL_BACKGROUND_COLOR);
	SetLowUIColor(B_PANEL_BACKGROUND_COLOR);
	SetFont(be_plain_font);
}

void
BmBodyFormatSwitch::SetHtml(bool html)
{
	if (html == mHtml)
		return;
	mHtml = html;
	Invalidate();
}

void
BmBodyFormatSwitch::FitHeight(float height)
{
	BFont font(be_plain_font);
	float size = font.Size();
	for (; size > 7.0f; size -= 0.5f) {
		font.SetSize(size);
		font_height fh;
		font.GetHeight(&fh);
		if (std::ceil(fh.ascent + fh.descent) <= height - 3)
			break;
	}
	SetFont(&font);
	Invalidate();
}

float
BmBodyFormatSwitch::SegmentWidth()
{
	float width = std::max(StringWidth(kLabels[0]), StringWidth(kLabels[1]));
	return std::ceil(width) + 2 * kLabelPadding;
}

float
BmBodyFormatSwitch::PreferredWidth()
{
	return 2 * SegmentWidth() - 1;
}

// the segments share their middle border
BRect
BmBodyFormatSwitch::SegmentFrame(int32 index)
{
	float width = SegmentWidth();
	float left = float(index) * (width - 1);
	return BRect(left, 0, left + width - 1, Bounds().bottom);
}

void
BmBodyFormatSwitch::Draw(BRect)
{
	BRect bounds = Bounds();
	SetHighUIColor(B_PANEL_BACKGROUND_COLOR);
	FillRect(bounds);

	BRect outline(0, 0, PreferredWidth() - 1, bounds.bottom);
	SetHighUIColor(B_CONTROL_BACKGROUND_COLOR);
	FillRoundRect(outline, kRadius, kRadius);

	font_height fh;
	GetFontHeight(&fh);
	for (int32 i = 0; i < 2; ++i) {
		BRect rect = SegmentFrame(i);
		bool active = (i == 1) == mHtml;
		if (active) {
			BRect fill = rect.InsetByCopy(1, 1);
			SetHighUIColor(B_CONTROL_HIGHLIGHT_COLOR);
			FillRoundRect(fill, kRadius - 1, kRadius - 1);
			SetHighUIColor(B_CONTROL_TEXT_COLOR);
		} else
			SetHighUIColor(B_CONTROL_TEXT_COLOR, B_LIGHTEN_1_TINT);
		float x = rect.left + std::floor((rect.Width() - StringWidth(kLabels[i])) / 2) + 1;
		float y = std::floor((rect.top + rect.bottom + fh.ascent - fh.descent) / 2) + 1;
		SetDrawingMode(B_OP_OVER);
		DrawString(kLabels[i], BPoint(x, y));
		SetDrawingMode(B_OP_COPY);
	}

	SetHighUIColor(B_CONTROL_BORDER_COLOR);
	StrokeRoundRect(outline, kRadius, kRadius);
	BRect divider = SegmentFrame(1);
	StrokeLine(divider.LeftTop(), divider.LeftBottom());
}

void
BmBodyFormatSwitch::MouseDown(BPoint where)
{
	for (int32 i = 0; i < 2; ++i) {
		if (!SegmentFrame(i).Contains(where))
			continue;
		bool html = i == 1;
		if (html != mHtml && mMailView && Window()) {
			BMessage msg(html ? BM_MAILVIEW_SHOWHTML : BM_MAILVIEW_SHOWPLAIN);
			Window()->PostMessage(&msg, mMailView);
		}
		return;
	}
	inherited::MouseDown(where);
}
