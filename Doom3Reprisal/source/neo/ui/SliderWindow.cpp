/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company.

This file is part of the Doom 3 GPL Source Code ("Doom 3 Source Code").

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/

#include "sys/platform.h"
#include "framework/KeyInput.h"
#include "ui/DeviceContext.h"
#include "ui/Window.h"
#include "ui/UserInterfaceLocal.h"

#include "ui/SliderWindow.h"

/*
============
idSliderWindow::CommonInit
============
*/
void idSliderWindow::CommonInit() {
	value = 0.0;
	thumbWidth = thumbHeight = 0.0f;
	low = 0.0;
	high = 100.0;
	stepSize = 1.0;
	thumbMat = declManager->FindMaterial("_default");
	buddyWin = NULL;

	cvar = NULL;
	cvar_init = false;
	liveUpdate = true;

	vertical = false;
	scrollbar = false;

	verticalFlip = false;
}

idSliderWindow::idSliderWindow(idDeviceContext *d, idUserInterfaceLocal *g) : idWindow(d, g) {
	dc = d;
	gui = g;
	CommonInit();
}

idSliderWindow::idSliderWindow(idUserInterfaceLocal *g) : idWindow(g) {
	gui = g;
	CommonInit();
}

idSliderWindow::~idSliderWindow() {

}

bool idSliderWindow::ParseInternalVar(const char *_name, idParser *src) {
	if (idStr::Icmp(_name, "stepsize") == 0 || idStr::Icmp(_name, "step") == 0) {
		stepSize = src->ParseFloat();
		return true;
	}
	if (idStr::Icmp(_name, "low") == 0) {
		low = src->ParseFloat();
		return true;
	}
	if (idStr::Icmp(_name, "high") == 0) {
		high = src->ParseFloat();
		return true;
	}
	if (idStr::Icmp(_name, "vertical") == 0) {
		vertical = src->ParseBool();
		return true;
	}
	if (idStr::Icmp(_name, "verticalflip") == 0) {
		verticalFlip = src->ParseBool();
		return true;
	}
	if (idStr::Icmp(_name, "scrollbar") == 0) {
		scrollbar = src->ParseBool();
		return true;
	}
	if ( !idStr::Icmp( _name, "percentState" ) || !idStr::Icmp( _name, "numberState" ) ) {
		displayPercent = !idStr::Icmp( _name, "percentState" );
		ParseString( src, displayState );
		return true;
	}
	if (idStr::Icmp(_name, "thumbSize") == 0) {
		thumbWidth = src->ParseFloat();
		src->ExpectTokenString(",");
		thumbHeight = src->ParseFloat();
		return true;
	}
	if (idStr::Icmp(_name, "thumbshader") == 0) {
		ParseString(src, thumbShader);
		declManager->FindMaterial(thumbShader);
		return true;
	}
	return idWindow::ParseInternalVar(_name, src);
}

idWinVar *idSliderWindow::GetWinVarByName(const char *_name, bool fixup, drawWin_t** owner) {

	if (idStr::Icmp(_name, "value") == 0) {
		return &value;
	}
	if (idStr::Icmp(_name, "cvar") == 0) {
		return &cvarStr;
	}
	if ( idStr::Icmp( _name, "liveUpdate" ) == 0 ) {
		return &liveUpdate;
	}
	if ( idStr::Icmp( _name, "cvarGroup" ) == 0 ) {
		return &cvarGroup;
	}

	return idWindow::GetWinVarByName(_name, fixup, owner);
}

const char *idSliderWindow::HandleEvent(const sysEvent_t *event, bool *updateVisuals) {

	if (!(event->evType == SE_KEY && event->evValue2)) {
		return "";
	}

	int key = event->evValue;

	if ( key == K_MOUSE1 ) {
		grabFraction = 0.0f;
		if ( fixedThumbSize > 0.0f && high > low ) {
			// Use track coordinates for both drawing and capture, including widescreen anchors.
			const float width = TrackThumbWidth();
			const float fromCenter = CursorFraction() - (value - low) / (high - low);
			if ( idMath::Fabs(fromCenter) * (drawRect.w - width) <= width * .5f )
				grabFraction = fromCenter;
		}
		SetCapture(this);
		RouteMouseCoords(0.0f, 0.0f);
		return "";
	}

	float step = stepSize;
	if ( key == K_MOUSE2 ) {
		const float target = low + ( high - low ) * idMath::ClampFloat(0.0f, 1.0f, CursorFraction());
		if ( idMath::Fabs( target - value ) < .0001f ) return "";
		if ( target < value ) step = -step;
	} else if ( key == K_LEFTARROW || key == K_KP_LEFTARROW ) {
		step = -step;
	} else if ( key != K_RIGHTARROW && key != K_KP_RIGHTARROW ) {
		return "";
	}
	value = idMath::ClampFloat( low, high, value + step );

	if (buddyWin) {
		buddyWin->HandleBuddyUpdate(this);
	} else {
		gui->SetStateFloat( cvarStr, value );
		UpdateCvar( false );
	}

	return "";
}


void idSliderWindow::SetBuddy(idWindow *buddy) {
	buddyWin = buddy;
}

void idSliderWindow::PostParse() {
	idWindow::PostParse();
	value = 0.0;
	thumbMat = declManager->FindMaterial(thumbShader);
	thumbMat->SetSort( SS_GUI );
	if (thumbWidth <= 0.0f || thumbHeight <= 0.0f) {
		thumbWidth = thumbMat->GetImageWidth();
		thumbHeight = thumbMat->GetImageHeight();
	}
	//vertical = state.GetBool("vertical");
	//scrollbar = state.GetBool("scrollbar");
	flags |= (WIN_HOLDCAPTURE | WIN_CANFOCUS);
	InitCvar();
}

void idSliderWindow::InitWithDefaults(const char *_name, const idRectangle &_rect, const idVec4 &_foreColor, const idVec4 &_matColor, const char *_background, const char *thumbShader, bool _vertical, bool _scrollbar, float logicalSize) {
	SetInitialState(_name);
	rect = _rect;
	foreColor = _foreColor;
	matColor = _matColor;
	thumbMat = declManager->FindMaterial(thumbShader);
	thumbMat->SetSort( SS_GUI );
	fixedThumbSize = logicalSize;
	thumbWidth = logicalSize > 0.0f ? logicalSize : thumbMat->GetImageWidth();
	thumbHeight = logicalSize > 0.0f ? logicalSize : thumbMat->GetImageHeight();
	background = declManager->FindMaterial(_background);
	background->SetSort( SS_GUI );
	vertical = _vertical;
	scrollbar = _scrollbar;
	flags |= WIN_HOLDCAPTURE;
}

void idSliderWindow::ReadFromSaveGame( idFile *savefile ) {
	// Legacy saves have a vertical child rect and track. Keep the current reader layout.
	const idRectangle layout = rect;
	const idMaterial *track = background;
	idWindow::ReadFromSaveGame( savefile );
	if ( fixedThumbSize > 0.0f ) {
		rect = layout;
		background = track;
	}
}

void idSliderWindow::SetRange(float _low, float _high, float _step) {
	low = _low;
	high = _high;
	stepSize = _step;
}

void idSliderWindow::SetValue(float _value) {
	value = _value;
}

void idSliderWindow::Draw(int time, float x, float y) {
	idVec4 color = foreColor;

	if ( !cvar && !buddyWin ) {
		return;
	}

	if ( !thumbWidth || !thumbHeight ) {
		thumbWidth = thumbMat->GetImageWidth();
		thumbHeight = thumbMat->GetImageHeight();
	}

	UpdateCvar( true );
	if ( !displayState.IsEmpty() ) {
		gui->SetStateString( displayState, va( "%d%s", idMath::Ftoi( value + 0.5f ), displayPercent ? "%" : "" ) );
	}
	if ( value > high ) {
		value = high;
	} else if ( value < low ) {
		value = low;
	}

	float range = high - low;

	if ( range <= 0.0f ) {
		return;
	}

	const float handle = TrackThumbWidth();
	float thumbPos = (range) ? (value - low) / range : 0.0;
	if (vertical) {
		if ( verticalFlip ) {
			thumbPos = 1.f - thumbPos;
		}
		thumbPos *= drawRect.h - thumbHeight;
		thumbPos += drawRect.y;
		thumbRect.y = thumbPos;
		thumbRect.x = drawRect.x;
	} else {
		thumbPos *= drawRect.w - handle;
		thumbPos += drawRect.x;
		thumbRect.x = thumbPos;
		thumbRect.y = drawRect.y;
	}
	thumbRect.w = handle;
	thumbRect.h = thumbHeight;

	if ( hover && !noEvents && Contains(gui->CursorX(), gui->CursorY()) ) {
		color = hoverColor;
	} else {
		hover = false;
	}
	if ( flags & WIN_CAPTURE ) {
		color = hoverColor;
		hover = true;
	}

	if ( fixedThumbSize > 0.0f ) {
		const float y = thumbRect.y + 2.0f;
		const float h = Max(2.0f, thumbRect.h - 4.0f);
		const bool active = hover || (flags & WIN_CAPTURE);
		dc->DrawFilledRect(thumbRect.x, y, handle, h, idVec4(.30f,.52f,.54f,active ? .95f : .76f));
		dc->DrawRect(thumbRect.x, y, handle, h, 1, idVec4(.66f,.86f,.86f,.85f));
		const float middle = thumbRect.x + handle * .5f;
		for ( int i = -1; i <= 1; ++i )
			dc->DrawFilledRect(middle + i*3.0f, y+2, 1.0f, Max(1.0f,h-4), idVec4(.75f,.9f,.9f,.8f));
		return;
	}
	dc->DrawMaterial(thumbRect.x, thumbRect.y, thumbRect.w, thumbRect.h, thumbMat, color);
	if ( flags & WIN_FOCUS ) {
		dc->DrawRect(thumbRect.x+1.0f, thumbRect.y+1.0f, thumbRect.w-2.0f, thumbRect.h-2.0f, 1.0f, color);
	}
}


void idSliderWindow::DrawBackground(const idRectangle &_drawRect) {
	if ( !cvar && !buddyWin ) {
		return;
	}

	if ( fixedThumbSize > 0.0f ) {
		const bool enabled = high > low;
		dc->DrawFilledRect(_drawRect.x, _drawRect.y + 2, _drawRect.w, _drawRect.h - 4,
		                   idVec4(.14f,.28f,.29f,enabled ? .8f : .42f));
		dc->DrawRect(_drawRect.x, _drawRect.y + 2, _drawRect.w, _drawRect.h - 4, 1,
		             idVec4(.40f,.63f,.64f,enabled ? .8f : .34f));
		return;
	}
	if ( high - low <= 0.0f ) return;

	idRectangle r = _drawRect;
	if (!scrollbar) {
		if ( vertical ) {
			r.y += thumbHeight / 2.f;
			r.h -= thumbHeight;
		} else {
			r.x += thumbWidth / 2.0;
			r.w -= thumbWidth;
		}
	}
	idWindow::DrawBackground(r);
}

float idSliderWindow::TrackThumbWidth() const {
	if ( fixedThumbSize <= 0 || vertical || pageSize <= 0 ) return thumbWidth;
	const float width = Max(0.0f, drawRect.w);
	return idMath::ClampFloat(Min(22.0f, width), width, width * pageSize / (pageSize + Max(0.0f, high - low)));
}

float idSliderWindow::CursorFraction() const {
	const float handle = TrackThumbWidth();
	idRectangle r = drawRect;
	r.x = actualX;
	r.y = actualY;
	// The draw code moves the handle centre between these two endpoints.
	r.x += handle * .5f;
	r.y += thumbHeight * .5f;
	r.w -= handle;
	r.h -= thumbHeight;

	// DG: adjust r for anchors, like in idWindow::Contains()
	idVec2 scale, offset;
	if ( cstAnchor != idDeviceContext::CST_ANCHOR_NONE &&
		 idDeviceContext::CstGetParams( cstAnchor, cstAnchorTo, cstAnchorFactor, scale, offset ) ) {
		r.x = r.x * scale.x + offset.x;
		r.y = r.y * scale.y + offset.y;
		r.w *= scale.x;
		r.h *= scale.y;
	}

	const float span = vertical ? r.h : r.w;
	const float offsetAlongTrack = vertical ? gui->CursorY() - r.y : gui->CursorX() - r.x;
	const float pct = span > 0.0f ? offsetAlongTrack / span : 0.0f;
	return vertical && verticalFlip ? 1.0f - pct : pct;
}

const char *idSliderWindow::RouteMouseCoords(float xd, float yd) {
	if (!(flags & WIN_CAPTURE)) return "";
	value = low + (high - low) * idMath::ClampFloat(0.0f, 1.0f, CursorFraction() - grabFraction);

	if (buddyWin) {
		buddyWin->HandleBuddyUpdate(this);
	} else {
		gui->SetStateFloat( cvarStr, value );
	}
	UpdateCvar( false );

	return "";
}


void idSliderWindow::Activate(bool activate, idStr &act) {
	idWindow::Activate(activate, act);
	if ( activate ) {
		UpdateCvar( true, true );
	}
}

/*
============
idSliderWindow::InitCvar
============
*/
void idSliderWindow::InitCvar( ) {
	if ( cvarStr[0] == '\0' ) {
		if ( !buddyWin ) {
			common->Warning( "idSliderWindow::InitCvar: gui '%s' window '%s' has an empty cvar string", gui->GetSourceFile(), name.c_str() );
		}
		cvar_init = true;
		cvar = NULL;
		return;
	}

	cvar = cvarSystem->Find( cvarStr );
	if ( !cvar ) {
		common->Warning( "idSliderWindow::InitCvar: gui '%s' window '%s' references undefined cvar '%s'", gui->GetSourceFile(), name.c_str(), cvarStr.c_str() );
		cvar_init = true;
		return;
	}
}

/*
============
idSliderWindow::UpdateCvar
============
*/
void idSliderWindow::UpdateCvar( bool read, bool force ) {
	if ( buddyWin || !cvar ) {
		return;
	}
	if ( force || liveUpdate ) {
		value = cvar->GetFloat();
		if ( value != gui->State().GetFloat( cvarStr ) ) {
			if ( read ) {
				gui->SetStateFloat( cvarStr, value );
			} else {
				value = gui->State().GetFloat( cvarStr );
				if ( cvar->GetFlags() & CVAR_INTEGER ) {
					value = idMath::Rint( value );
				}
				cvar->SetFloat( value );
			}
		}
	}
}

/*
============
idSliderWindow::RunNamedEvent
============
*/
void idSliderWindow::RunNamedEvent( const char* eventName ) {
	idStr event, group;

	if ( !idStr::Cmpn( eventName, "cvar read ", 10 ) ) {
		event = eventName;
		group = event.Mid( 10, event.Length() - 10 );
		if ( !group.Cmp( cvarGroup ) ) {
			UpdateCvar( true, true );
		}
	} else if ( !idStr::Cmpn( eventName, "cvar write ", 11 ) ) {
		event = eventName;
		group = event.Mid( 11, event.Length() - 11 );
		if ( !group.Cmp( cvarGroup ) ) {
			UpdateCvar( false, true );
		}
	}
}
