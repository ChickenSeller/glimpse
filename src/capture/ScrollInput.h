#pragma once

// Input injection for scrolling capture. Implemented on Windows only so far
// (Platform::supportsScrollingCapture()); elsewhere these do nothing.
namespace ScrollInput {

// Which wheel the functions below turn and hold back: the vertical one
// (the default), or the horizontal one, for content that scrolls sideways.
void setHorizontal(bool horizontal);

// Sideways, wheel() first turns the horizontal wheel, which many programs
// ignore. When that scrolled nothing, this moves on to the next way: the
// vertical wheel with Shift held, then the window's own horizontal scroll
// bar (WM_HSCROLL). False when there is none left. setHorizontal() starts
// over from the horizontal wheel.
bool nextHorizontalWay();

// Turns the mouse wheel under the pointer; negative notches scroll down (or
// right, horizontally).
void wheel(int notches);
// The vertical wheel, also while setHorizontal(true) (for scrolling both
// ways), without starting the ways to scroll sideways over.
void verticalWheel(int notches);
// Where the window under the pointer (or the nearest one around it with
// such a scroll bar) is scrolled, by its own standard scroll bar, in the
// program's units (pixels, lines...); unknown for programs that draw their
// own (browsers, most modern ones). Tells scrolling over blank content,
// which shows no change, from the end of it.
struct ScrollState {
    bool known = false;
    int position = 0;
    int minimum = 0;
    int maximum = 0;
    int page = 0;
    bool atStart() const { return position <= minimum; }
    bool atEnd() const { return position >= maximum - (page > 0 ? page - 1 : 0); }
};
ScrollState scrollState(bool horizontal);

// The part of the window under the pointer that scrolls, by the same
// standard scroll bars: its client area, without the scroll bars, in
// physical screen pixels; and where the pointer is in the same pixels, to
// place it among logical ones. Unknown as for scrollState().
struct ScrollView {
    bool known = false;
    int left = 0, top = 0, right = 0, bottom = 0; // right and bottom exclusive
    int pointerX = 0, pointerY = 0;
};
ScrollView scrollView();

// As if the user turned the wheel (not marked as Glimpse's); for tests.
void userWheel(int notches);

// Whether Esc is down or was pressed since the last call, whichever window
// has the focus (the scrolled application usually does).
bool escapePressed();

// Watches for the user turning the wheel themselves (not wheel()) while on.
void watchUser(bool on);
// Whether the user turned the wheel since the last call while watching.
bool userScrolled();

// While on, the user's turns of the wheel are held back instead of reaching
// any window, and passed on by passOnPending(): scrolling capture passes
// them on step by step, never further than it can follow. Horizontally,
// that is the horizontal wheel (a touchpad's sideways swipe, a tilt wheel)
// and the vertical one turned with Shift held; the vertical wheel alone
// still scrolls the other way, unheld.
void pace(bool on);
// Passes on up to `limit` wheel units (120 a notch; parts of a notch scroll
// part of the way in most applications) of what the user turned, in their
// direction, as they turned it; returns how much, negative for down (or
// right). 0 when nothing is pending.
int passOnPending(int limit);

// Whether the window under the pointer runs with higher rights than Glimpse
// (as administrator), so that Windows drops the wheel input sent to it.
bool targetOutOfReach();

} // namespace ScrollInput
