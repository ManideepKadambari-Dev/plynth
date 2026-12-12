#include "FramelessWindow_win.h"

#include "TitleBar.h"
#include "theme/Theme.h"

#include <QWidget>
#include <QWindow>

#include <algorithm>

#include <dwmapi.h>
#include <windows.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <windowsx.h>

namespace plynth::app::win {

namespace {

// Physical pixel size of the resize border for the window's current display scale.
int borderThickness(const QWidget& window)
{
    return qRound(Theme::instance().resizeBorder() * window.devicePixelRatioF());
}

// Tells whether the window is currently maximized according to Windows.
bool isMaximizedNow(HWND hwnd)
{
    WINDOWPLACEMENT placement{};
    placement.length = sizeof(placement);
    return GetWindowPlacement(hwnd, &placement) && placement.showCmd == SW_SHOWMAXIMIZED;
}

// Works out what is under the mouse and returns the matching Windows hit test code.
LRESULT hitTest(QWidget& window, TitleBar& titleBar, HWND hwnd, LPARAM lParam)
{
    RECT rect{};
    GetWindowRect(hwnd, &rect);
    const int x = GET_X_LPARAM(lParam);
    const int y = GET_Y_LPARAM(lParam);

    if (!isMaximizedNow(hwnd)) {
        const int b = borderThickness(window);
        const bool left = x < rect.left + b;
        const bool right = x >= rect.right - b;
        const bool top = y < rect.top + b;
        const bool bottom = y >= rect.bottom - b;
        if (top && left)
            return HTTOPLEFT;
        if (top && right)
            return HTTOPRIGHT;
        if (bottom && left)
            return HTBOTTOMLEFT;
        if (bottom && right)
            return HTBOTTOMRIGHT;
        if (left)
            return HTLEFT;
        if (right)
            return HTRIGHT;
        if (top)
            return HTTOP;
        if (bottom)
            return HTBOTTOM;
    }

    POINT clientPoint = {x, y};
    ScreenToClient(hwnd, &clientPoint);
    const qreal ratio = window.devicePixelRatioF();
    const QPoint inWindow(qRound(clientPoint.x / ratio), qRound(clientPoint.y / ratio));
    if (titleBar.geometry().contains(inWindow)) {
        switch (titleBar.hitTest(inWindow - titleBar.pos())) {
        case TitleBar::Hit::Caption:
            return HTCAPTION;
        case TitleBar::Hit::MaximizeButton:
            return HTMAXBUTTON;
        case TitleBar::Hit::Client:
            return HTCLIENT;
        }
    }
    return HTCLIENT;
}

// The place of a maximised window on a monitor: its work area with the window frame past each edge, the way
// Windows maximises every window with a frame. The frame is off the screen or under the task bar.
RECT maximizedFrame(HMONITOR monitor, const RECT& work)
{
    // The scale of the monitor the window is maximised on, which is not the window's own after a move.
    UINT dpi = 0;
    UINT unusedY = 0;
    if (FAILED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi, &unusedY)) || dpi == 0)
        dpi = 96;
    const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    const int x = GetSystemMetricsForDpi(SM_CXFRAME, dpi) + padding;
    const int y = GetSystemMetricsForDpi(SM_CYFRAME, dpi) + padding;
    return RECT{work.left - x, work.top - y, work.right + x, work.bottom + y};
}

// Gives the work area and the whole area of a monitor, in physical pixels. A task bar that hides itself takes no
// room from the work area, so one pixel is left on its edge for the mouse to reach it when the window is maximised.
bool monitorAreas(HMONITOR monitor, RECT& work, RECT& full)
{
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    if (monitor == nullptr || !GetMonitorInfo(monitor, &info))
        return false;
    work = info.rcWork;
    full = info.rcMonitor;
    const UINT edges[] = {ABE_LEFT, ABE_TOP, ABE_RIGHT, ABE_BOTTOM};
    for (const UINT edge : edges) {
        APPBARDATA bar{};
        bar.cbSize = sizeof(bar);
        bar.uEdge = edge;
        bar.rc = info.rcMonitor;
        if (SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar) == 0)
            continue;
        if (edge == ABE_LEFT && work.left == full.left)
            work.left += 1;
        else if (edge == ABE_TOP && work.top == full.top)
            work.top += 1;
        else if (edge == ABE_RIGHT && work.right == full.right)
            work.right -= 1;
        else if (edge == ABE_BOTTOM && work.bottom == full.bottom)
            work.bottom -= 1;
    }
    return true;
}

// Asks Windows to tell us when the mouse leaves the non-client area.
void trackNcLeave(HWND hwnd)
{
    TRACKMOUSEEVENT track{};
    track.cbSize = sizeof(track);
    track.dwFlags = TME_LEAVE | TME_NONCLIENT;
    track.hwndTrack = hwnd;
    TrackMouseEvent(&track);
}

}

// Adds the standard window styles back so Windows provides snap, shadow and animations.
void enableNativeFrame(QWidget& window)
{
    const HWND hwnd = reinterpret_cast<HWND>(window.winId());
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style |= WS_THICKFRAME | WS_CAPTION | WS_MAXIMIZEBOX | WS_MINIMIZEBOX | WS_SYSMENU;
    SetWindowLongPtr(hwnd, GWL_STYLE, style);

    const MARGINS margins = {0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

// Handles the window messages that make the custom title bar behave like a system one.
bool handleNativeEvent(QWidget& window, TitleBar& titleBar, void* message, qintptr* result)
{
    MSG* msg = static_cast<MSG*>(message);
    switch (msg->message) {
    case WM_NCCALCSIZE: {
        if (!msg->wParam)
            return false;
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(msg->lParam);
        RECT work{};
        RECT full{};
        // The proposed rectangle is where the window is going, so a move to another monitor uses that monitor.
        if ((IsZoomed(msg->hwnd) || isMaximizedNow(msg->hwnd)) &&
            monitorAreas(MonitorFromRect(&params->rgrc[0], MONITOR_DEFAULTTONEAREST), work, full))
            params->rgrc[0] = work;
        *result = 0;
        return true;
    }
    case WM_GETMINMAXINFO: {
        RECT work{};
        RECT full{};
        const HMONITOR monitor = MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
        if (!monitorAreas(monitor, work, full))
            return false;
        // A maximised window is the work area with the frame Windows hangs past each edge, as for any window
        // with a frame; its client area is the work area exactly (WM_NCCALCSIZE).
        const RECT frame = maximizedFrame(monitor, work);
        auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam);
        info->ptMaxPosition.x = frame.left - full.left;
        info->ptMaxPosition.y = frame.top - full.top;
        info->ptMaxSize.x = frame.right - frame.left;
        info->ptMaxSize.y = frame.bottom - frame.top;
        const bool zoomed = IsZoomed(msg->hwnd) && !IsIconic(msg->hwnd);
        const RECT& limit = zoomed ? frame : full;
        info->ptMaxTrackSize.x = limit.right - limit.left;
        info->ptMaxTrackSize.y = limit.bottom - limit.top;
        const qreal ratio = window.devicePixelRatioF();
        info->ptMinTrackSize.x = (std::min)(qRound(window.minimumWidth() * ratio), static_cast<int>(work.right - work.left));
        info->ptMinTrackSize.y = (std::min)(qRound(window.minimumHeight() * ratio), static_cast<int>(work.bottom - work.top));
        *result = 0;
        return true;
    }
    case WM_WINDOWPOSCHANGING: {
        // A maximised window keeps the place Windows gives it. Only a resize, as when the content asks for more
        // room, is put back to the maximised size, so the window never grows past the screen. Nothing else is
        // changed, so Windows and Plynth never move the window back and forth.
        auto* pos = reinterpret_cast<WINDOWPOS*>(msg->lParam);
        RECT work{};
        RECT full{};
        const bool resizes = (pos->flags & SWP_NOSIZE) == 0 && (pos->flags & SWP_HIDEWINDOW) == 0;
        RECT target{pos->x, pos->y, pos->x + pos->cx, pos->y + pos->cy};
        const HMONITOR monitor = (pos->flags & SWP_NOMOVE) == 0 ? MonitorFromRect(&target, MONITOR_DEFAULTTONEAREST)
                                                                : MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST);
        if (resizes && IsZoomed(msg->hwnd) && !IsIconic(msg->hwnd) && monitorAreas(monitor, work, full)) {
            const RECT frame = maximizedFrame(monitor, work);
            pos->x = frame.left;
            pos->y = frame.top;
            pos->cx = frame.right - frame.left;
            pos->cy = frame.bottom - frame.top;
            pos->flags &= ~SWP_NOMOVE;
        }
        return false;
    }
    case WM_NCHITTEST:
        *result = hitTest(window, titleBar, msg->hwnd, msg->lParam);
        return true;
    case WM_NCMOUSEMOVE:
        if (msg->wParam == HTMAXBUTTON) {
            titleBar.maximizeButton()->setHovered(true);
            trackNcLeave(msg->hwnd);
        } else {
            titleBar.maximizeButton()->setHovered(false);
        }
        return false;
    case WM_NCMOUSELEAVE:
        titleBar.maximizeButton()->setHovered(false);
        titleBar.maximizeButton()->setPressedLook(false);
        return false;
    case WM_NCLBUTTONDBLCLK:
    case WM_NCLBUTTONDOWN:
        if (msg->wParam == HTMAXBUTTON) {
            titleBar.maximizeButton()->setPressedLook(true);
            *result = 0;
            return true;
        }
        return false;
    case WM_NCLBUTTONUP:
        if (msg->wParam == HTMAXBUTTON) {
            titleBar.maximizeButton()->setPressedLook(false);
            titleBar.maximizeToggleRequested();
            *result = 0;
            return true;
        }
        return false;
    default:
        return false;
    }
}

}
