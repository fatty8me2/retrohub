#pragma once
/* The View picker: every way to show the library in one list (the View button in the Library's top bar / the desk's toolbar, and
 * Settings > General > View). Library desk is one setting (Settings::ui_layout "desk"); the others are Traditional with an All Games
 * layout (Settings::lib_layout, libview_logic.h). Pure: unit tested by hub_desk_test. */
#include "desk_logic.h"
#include "libview_logic.h"

#include <string>

namespace hubui {

enum class ViewPick { Desk = 0, Grid, List, Compact, Showcase, Shelf, Cases };
constexpr int kViewPicks = 7;   // menu order: Library desk first (the default), then Traditional's layouts

inline const char* view_pick_name(ViewPick v) {
    switch (v) {
        case ViewPick::Desk: return "Library desk";
        case ViewPick::Grid: return "Grid";
        case ViewPick::List: return "List";
        case ViewPick::Compact: return "Compact";
        case ViewPick::Showcase: return "Showcase";
        case ViewPick::Shelf: return "Shelf";
        default: return "Cases";
    }
}
inline const char* view_pick_blurb(ViewPick v) {   // one line under the name in the menu
    switch (v) {
        case ViewPick::Desk: return "Your games in a list, the selected game open beside it";
        case ViewPick::Grid: return "Covers in a grid";
        case ViewPick::List: return "A table with columns you can sort";
        case ViewPick::Compact: return "Small covers, many at once";
        case ViewPick::Showcase: return "One big cover at a time";
        case ViewPick::Shelf: return "Games standing on shelves";
        default: return "Game cases in a carousel";
    }
}

/* ViewPick <-> LibLayout for the Traditional picks (Desk has no LibLayout) */
inline LibLayout view_pick_layout(ViewPick v) {
    switch (v) {
        case ViewPick::List: return LibLayout::List;
        case ViewPick::Compact: return LibLayout::Compact;
        case ViewPick::Showcase: return LibLayout::Showcase;
        case ViewPick::Shelf: return LibLayout::Shelf;
        case ViewPick::Cases: return LibLayout::Cases;
        default: return LibLayout::Grid;
    }
}
inline ViewPick view_pick_from_layout(LibLayout l) {
    switch (l) {
        case LibLayout::List: return ViewPick::List;
        case LibLayout::Compact: return ViewPick::Compact;
        case LibLayout::Showcase: return ViewPick::Showcase;
        case LibLayout::Shelf: return ViewPick::Shelf;
        case LibLayout::Cases: return ViewPick::Cases;
        default: return ViewPick::Grid;
    }
}

/* the view the two stored settings describe */
inline ViewPick view_pick_current(const std::string& ui_layout, const std::string& lib_layout) {
    return hubdesk::is_desk(ui_layout) ? ViewPick::Desk : view_pick_from_layout(layout_from_key(lib_layout));
}

}  // namespace hubui
