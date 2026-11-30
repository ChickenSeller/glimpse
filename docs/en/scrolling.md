---
description: Scrolling and stitching long pages, documents and lists, scrolling by hand, and what to do when it goes wrong.
---

# Scrolling Capture

Scrolling capture takes more than fits on the screen, such as a long web page, a chat history or a long list: Glimpse scrolls, captures as it goes and stitches the parts into one tall image.

::: warning Experimental
Scrolling capture is available on Windows only and still experimental. Some programs scroll in unusual ways, and the parts may not line up exactly.
:::

## Scrolling automatically

1. Click **Scrolling** on the toolbar, or press <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>9</kbd>.
2. Choose the area to scroll:
   - Move the pointer over a scrollable control (a web page, a document, a list) and click; or
   - Drag a rectangle, then click inside it where to scroll.
3. Glimpse scrolls down and stitches; the height so far is shown above the area.
4. It stops by itself at the end of the content. Press <kbd>Esc</kbd> or click **Stop** to stop earlier.

In programs with standard system scroll bars, such as Notepad++, scrolling over blank content (past the end of short lines) goes on by where the scroll bar is, instead of ending there.

The tall image opens in the preview window, to save, copy or edit. See [Preview and Editor](./editor).

## Scrolling sideways

The panel beside the area has three direction buttons, each explained when the pointer rests on it: **Down** (the default), **Right** and **Both Ways**. For content that goes on to the right (a wide table, a timeline), click **Right** before anything is stitched: Glimpse scrolls to the right and stitches a wide image. Once stitching has begun, the direction can no longer be changed. The direction is remembered for the next scrolling capture.

Some programs ignore the horizontal wheel. Glimpse then turns the wheel with <kbd>Shift</kbd> held instead, or works the window's horizontal scroll bar.

## Scrolling both ways

For content that goes on both down and to the right (a wide and long table), choose **Both Ways** before clicking where to scroll. Glimpse first scrolls to the top left of the content, then captures it row by row, back and forth: the first row scrolled to the right to its end, down a little, the next row to the left, and so on until the bottom. One image of the whole content comes out.

Scrolling both ways asks more of the area: pick only the part that scrolls, without tabs, toolbars and above all the horizontal scroll bar, or they are stitched in again and again (the hint beside the area says so once **Both Ways** is chosen). In programs with standard system scroll bars, such as Notepad++, Glimpse narrows the area to the content by itself.

Scrolling both ways is automatic only, and cannot be undone; turning the wheel yourself ends the capture with the rows so far. Very large content stops at a size limit.

## Scrolling by hand

- Turn the mouse wheel while Glimpse scrolls to take over.
- Hold <kbd>Ctrl</kbd> while choosing the area to scroll yourself from the start.

Scroll what you want through the area and Glimpse stitches it. If you scroll too far at once to line the parts up, it says "Not lined up: scroll back a little".

## Taking back the last part

If the last part stitched on is wrong, click **Undo** or press <kbd>Ctrl</kbd>+<kbd>Z</kbd>, and scroll that part again.

## Preview

Beside the area, where there is room, Glimpse shows the image stitched so far, so that a misalignment is seen while it can still be fixed. Both ways, it builds up block by block at one scale, following where the stitching is. In **Settings > General**, uncheck **Show a preview during scrolling capture** or change its opacity.

## Windows running as administrator

Windows does not let programs scroll a window that runs as administrator. For such a window Glimpse offers:

- **Restart as Administrator**: Glimpse restarts as administrator and can then scroll it;
- **Scroll Myself**: you turn the wheel, and Glimpse stitches as usual.
