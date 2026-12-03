/*
 * Copyright 2026, Thomas Lecomte.
 * All rights reserved. Distributed under the terms of the GNU GPL v2.
 */

#ifndef _BmBodyFormatSwitch_h
#define _BmBodyFormatSwitch_h

#include <View.h>

/*------------------------------------------------------------------------------*\
	BmBodyFormatSwitch
		-	a two-segment switch "Plain text | HTML" in the bottom line of the
			mail view's scroll view, left of the horizontal scroll bar; shown
			when a mail has an HTML body
		-	a click sends BM_MAILVIEW_SHOWPLAIN or BM_MAILVIEW_SHOWHTML to the
			mail view, which calls SetHtml() once the mail is redisplayed
\*------------------------------------------------------------------------------*/
class BmBodyFormatSwitch : public BView {
	typedef BView inherited;

public:
	BmBodyFormatSwitch(BView* mailView);

	void SetHtml(bool html);
	// sizes the font to the given height (that of the scroll bar)
	void FitHeight(float height);
	float PreferredWidth();

	void Draw(BRect updateRect);
	void MouseDown(BPoint where);

private:
	float SegmentWidth();
	BRect SegmentFrame(int32 index);

	BView* mMailView;
	bool mHtml;

	BmBodyFormatSwitch(const BmBodyFormatSwitch&);
	BmBodyFormatSwitch operator=(const BmBodyFormatSwitch&);
};

#endif
