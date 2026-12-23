#include "DivideGesture.h"

#include "model/Tools.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <iterator>

namespace sl::ui::roll
{
    int DivideGesture::stepped (int from, int steps, bool onLadder) noexcept
    {
        if (! onLadder)
            return std::clamp (from + std::clamp (steps, -model::kMaxDivide, model::kMaxDivide), 1, model::kMaxDivide);
        int at = from;
        for (int i = std::min (std::abs (steps), (int) ladder.size()); i > 0; --i)
        {
            if (steps > 0)
            {
                const auto up = std::upper_bound (ladder.begin(), ladder.end(), at);
                at = up != ladder.end() ? *up : ladder.back();
            }
            else
            {
                const auto down = std::lower_bound (ladder.begin(), ladder.end(), at);
                at = down != ladder.begin() ? *std::prev (down) : ladder.front();
            }
        }
        return at;
    }

    bool DivideGesture::isOverSelected (double x, double y)
    {
        const auto st = tools.rollState();
        if (st.mode != 1 || st.selected.empty() || g.isDragging())
            return false;
        g.sync();
        const auto c = tools.clip();
        const auto hit = g.geometry().hitNote (*c, st, x, y);
        return hit != nullptr && st.isSelected (hit->id);
    }

    void DivideGesture::openAt()
    {
        open = true;
        n = 1;
        typing = false;
        part = 0.0;
        clip = tools.clip();
        selected = tools.rollState().selected;
    }

    bool DivideGesture::wheel (double x, double y, double delta, bool shift, bool onBadge)
    {
        if (open && isStale())
            cancel();
        if (! (open && onBadge) && ! isOverSelected (x, y))
        {
            cancel();
            return false;
        }
        if (! open)
            openAt();
        if (! std::isfinite (delta))
            return true;
        if ((delta > 0.0 && part < 0.0) || (delta < 0.0 && part > 0.0))
            part = 0.0;   // the wheel turned round
        part += delta / notch;
        const double whole = std::trunc (part + (part > 0.0 ? 1e-9 : -1e-9));
        part -= whole;
        if (const int steps = (int) std::clamp (whole, -1000.0, 1000.0); steps != 0)
        {
            n = stepped (n, steps, shift);
            typing = false;
        }
        return true;
    }

    bool DivideGesture::move (double x, double y, bool onBadge)
    {
        if (open && (isStale() || ! (onBadge || isOverSelected (x, y))))
            cancel();
        return open;
    }

    bool DivideGesture::press (double x, double y, bool onBadge)
    {
        if (! move (x, y, onBadge))
            return false;
        if (isOverSelected (x, y))
            commit();
        else
            cancel();   // beside the badge, where the preview only waits for the pointer: nothing changes
        return true;
    }

    void DivideGesture::typeDigit (int digit)
    {
        if (! open || digit < 0 || digit > 9)
            return;
        const int next = typing ? n * 10 + digit : digit;
        if (next == 0)
            return;   // a count never starts with 0
        n = std::min (next, model::kMaxDivide);
        typing = true;
    }

    void DivideGesture::backspace()
    {
        if (! open)
            return;
        typing = n >= 10;   // the last digit gone: the next one starts again
        n = std::max (1, n / 10);
    }

    void DivideGesture::setCount (int count)
    {
        if (! open)
            return;
        n = std::clamp (count, 1, model::kMaxDivide);
        typing = false;
    }

    bool DivideGesture::commit()
    {
        if (! open)
            return false;
        const bool stale = isStale();
        const int by = n;
        cancel();
        return ! stale && by > 1 && tools.divide (by);
    }

    void DivideGesture::cancel() noexcept
    {
        open = false;
        n = 1;
        typing = false;
        part = 0.0;
        clip.reset();
        selected.clear();
    }

    bool DivideGesture::isStale() const
    {
        const auto st = tools.rollState();
        return st.mode != 1 || tools.clip() != clip || st.selected != selected;
    }
}
