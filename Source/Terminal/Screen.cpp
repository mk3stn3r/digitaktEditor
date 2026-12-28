#include "Screen.h"

#include <clocale>
#include <cstring>

#ifdef _WIN32
 #include <curses.h>            // PDCurses, built with this program
#else
 #include <langinfo.h>
 #define NCURSES_WIDECHAR 1
 #define NCURSES_NOMACROS 1
 #ifdef __APPLE__
  #define _XOPEN_SOURCE_EXTENDED 1
 #endif
 #include <curses.h>
#endif

// The ncurses that comes with macOS has an older mouse interface that does not
// know the wheel turning down.
#ifndef BUTTON5_PRESSED
 #define BUTTON5_PRESSED 0
#endif

namespace term
{

std::function<void()> background;

namespace
{
    bool isUtf8 = false, colours256 = false;

    int attributes (Role r, bool bold)
    {
        int a = COLOR_PAIR (r);
        // Eight colours only: bright ones exist through bold.
        const bool alwaysBright = r == panelBright || r == menuHot || r == menuCursorHot
                               || r == trig || r == trigNote || r == trigSample || r == error
                               || r == led || r == status;
        if (bold || alwaysBright) a |= A_BOLD;
        return a;
    }

    void pair (Role r, int fg, int bg) { init_pair ((short) r, (short) fg, (short) bg); }

    void setUpColours()
    {
        start_color();
        colours256 = COLORS >= 256;
        pair (panel,       COLOR_WHITE,  COLOR_BLUE);
        pair (frame,       COLOR_WHITE,  COLOR_BLUE);
        pair (panelBright, COLOR_YELLOW, COLOR_BLUE);
        pair (panelDim,    colours256 ? 68 : COLOR_CYAN, COLOR_BLUE);
        pair (cursor,      COLOR_BLACK,  COLOR_CYAN);
        pair (cursorOff,   COLOR_BLACK,  COLOR_WHITE);
        pair (menuBar,     COLOR_BLACK,  COLOR_CYAN);
        pair (menuHot,     COLOR_YELLOW, COLOR_CYAN);
        pair (menuItem,    COLOR_WHITE,  COLOR_CYAN);
        pair (menuCursor,  COLOR_WHITE,  COLOR_BLACK);
        pair (menuCursorHot, COLOR_YELLOW, COLOR_BLACK);
        pair (keyNumber,   COLOR_WHITE,  COLOR_BLACK);
        pair (keyLabel,    COLOR_BLACK,  COLOR_CYAN);
        pair (dialog,      COLOR_BLACK,  COLOR_WHITE);
        pair (dialogTitle, COLOR_BLUE,   COLOR_WHITE);
        pair (dialogField, COLOR_BLACK,  COLOR_CYAN);
        pair (dialogFocus, COLOR_WHITE,  COLOR_BLACK);
        pair (error,       COLOR_WHITE,  COLOR_RED);
        pair (status,      COLOR_WHITE,  COLOR_BLACK);
        pair (trig,        COLOR_CYAN,   COLOR_BLUE);
        pair (trigNote,    COLOR_YELLOW, COLOR_BLUE);
        pair (trigSample,  COLOR_GREEN,  COLOR_BLUE);
        pair (trigWeak,    COLOR_WHITE,  COLOR_BLUE);
        pair (playhead,    COLOR_BLACK,  COLOR_GREEN);
        // The Digitakt's own yellow-green and orange, where there are enough
        // colours for them.
        pair (led,         colours256 ? 190 : COLOR_GREEN,  COLOR_BLACK);
        pair (ledDim,      colours256 ? 64  : COLOR_GREEN,  COLOR_BLACK);
        pair (orange,      colours256 ? 208 : COLOR_YELLOW, COLOR_BLUE);
        pair (orangeBox,   COLOR_BLACK,  colours256 ? 208 : COLOR_YELLOW);
    }
}

void open()
{
    std::setlocale (LC_ALL, "");
   #ifdef _WIN32
    isUtf8 = true;              // PDCurses takes UTF-8 and writes Unicode
   #else
    isUtf8 = std::strcmp (nl_langinfo (CODESET), "UTF-8") == 0;
   #endif
    initscr();
    raw();                          // Ctrl+S, Ctrl+Q and Ctrl+Z are ours
    noecho();
    nonl();                         // tells Enter from Ctrl+J
    keypad (stdscr, TRUE);
   #ifndef _WIN32
    set_escdelay (25);          // Windows reports Escape as a key, not a byte
   #endif
    curs_set (0);
    mousemask (BUTTON1_PRESSED | BUTTON1_CLICKED | BUTTON4_PRESSED | BUTTON5_PRESSED, nullptr);
    mouseinterval (0);
    setUpColours();
}

void close()       { if (! isendwin()) endwin(); }
bool utf8()        { return isUtf8; }
int  width()       { return COLS; }
int  height()      { return LINES; }
const char* glyph (const char* fancy, const char* plain) { return isUtf8 ? fancy : plain; }

void put (int x, int y, const juce::String& text, Role r, bool bold)
{
    if (y < 0 || y >= LINES || x >= COLS) return;
    attrset (attributes (r, bold));
    const auto cut = text.substring (0, juce::jmax (0, COLS - x));
    mvaddstr (y, x, cut.toRawUTF8());
}

void field (int x, int y, int w, const juce::String& text, Role r, bool bold)
{
    put (x, y, text.substring (0, w).paddedRight (' ', w), r, bold);
}

void fill (int x, int y, int w, int h, Role r)
{
    for (int i = 0; i < h; ++i) field (x, y + i, w, {}, r);
}

void box (int x, int y, int w, int h, Role r, Line line, const juce::String& title, Role titleRole)
{
    const bool d = line == Line::doubled;
    const juce::String across  = juce::String::fromUTF8 (glyph (d ? "═" : "─", d ? "=" : "-"));
    const juce::String upright = juce::String::fromUTF8 (glyph (d ? "║" : "│", "|"));
    auto corner = [&] (const char* one, const char* two)
        { return juce::String::fromUTF8 (glyph (d ? two : one, "+")); };
    const auto middle = juce::String::repeatedString (across, w - 2);
    put (x, y, corner ("┌", "╔") + middle + corner ("┐", "╗"), r);
    put (x, y + h - 1, corner ("└", "╚") + middle + corner ("┘", "╝"), r);
    for (int i = 1; i < h - 1; ++i) { put (x, y + i, upright, r); put (x + w - 1, y + i, upright, r); }
    if (title.isNotEmpty())
        put (x + juce::jmax (1, (w - title.length() - 2) / 2), y, " " + title + " ", titleRole);
}

void rule (int x, int y, int w, Role r)
{
    const auto bar = juce::String::fromUTF8 (glyph ("─", "-"));
    put (x, y, juce::String::fromUTF8 (glyph ("├", "+")) + juce::String::repeatedString (bar, w - 2)
                   + juce::String::fromUTF8 (glyph ("┤", "+")), r);
}

void shadow (int x, int y, int w, int h)
{
    auto darken = [] (int px, int py, int n)
    {
        if (py < 0 || py >= LINES || px >= COLS) return;
        mvchgat (py, px, juce::jmin (n, COLS - px), A_BOLD, menuCursor, nullptr);
    };
    for (int i = 1; i < h; ++i) darken (x + w, y + i, 2);
    darken (x + 2, y + h, w);
}

//== input =====================================================================
Event read (int ms)
{
    static bool escaped = false;
    static int  waited = 0;
    refresh();
    timeout (ms);
    wint_t c = 0;
    const int kind = get_wch (&c);
    if (kind == ERR)
    {
        // A lone Escape is reported once it is clear no digit follows.
        if (escaped && (waited += ms) >= 400) { escaped = false; return { escape }; }
        return {};
    }

    const bool wasEscaped = std::exchange (escaped, false);
    if (kind == KEY_CODE_YES)
    {
        if (c >= KEY_F (1) && c <= KEY_F (12)) return { f1 + (int) c - KEY_F (1) };
        switch (c)
        {
            case KEY_UP: return { up };         case KEY_DOWN: return { down };
            case KEY_LEFT: return { left };     case KEY_RIGHT: return { right };
            case KEY_HOME: return { home };     case KEY_END: return { end };
            case KEY_PPAGE: return { pageUp };  case KEY_NPAGE: return { pageDown };
            case KEY_BTAB: return { backTab };  case KEY_ENTER: return { enter };
            case KEY_BACKSPACE: return { backspace };
            // The Linux console's terminfo calls Ctrl+Z a key of its own.
            case KEY_SUSPEND: return { 26 };
            case KEY_DC: return { del };
            case KEY_RESIZE:
               #ifdef _WIN32
                resize_term (0, 0);         // take the window's new size
               #endif
                return { resized };
           #ifdef PADENTER
            case PADENTER: return { enter };
           #endif
            case KEY_MOUSE:
            {
                MEVENT m;
                if (getmouse (&m) != OK) return {};
                if (m.bstate & BUTTON4_PRESSED) return { up, m.x, m.y };
                if (m.bstate & BUTTON5_PRESSED) return { down, m.x, m.y };
                if ((m.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED)) == 0) return {};
                return { mouse, m.x, m.y };
            }
            default: return {};
        }
    }
    if (c == 27)
    {
        if (wasEscaped) return { escape };
        escaped = true;
        waited = 0;
        return {};
    }
    if (wasEscaped && c >= '0' && c <= '9') return { f1 + (c == '0' ? 9 : (int) c - '1') };
    if (c == 13 || c == 10) return { enter };
    if (c == 9)             return { tab };
    if (c == 127 || c == 8) return { backspace };
    return { (int) c };
}

//== dialogs ===================================================================
namespace
{
    /** Reads with everything behind the dialog kept alive. */
    Event wait()
    {
        for (;;)
        {
            const auto e = read (15);
            if (background != nullptr) background();
            if (e.key != none) return e;
        }
    }

    juce::StringArray wrap (const juce::String& text, int w)
    {
        juce::StringArray lines;
        for (const auto& paragraph : juce::StringArray::fromLines (text))
        {
            // An indented line is laid out already.
            if (paragraph.startsWith (" ")) { lines.add (paragraph.substring (0, w)); continue; }
            juce::String line;
            for (const auto& word : juce::StringArray::fromTokens (paragraph, " ", ""))
            {
                if (line.isNotEmpty() && line.length() + 1 + word.length() > w)
                    { lines.add (line); line.clear(); }
                line << (line.isEmpty() ? "" : " ") << word;
            }
            lines.add (line);
        }
        return lines;
    }

    struct Frame { int x, y, w, h; };

    Frame openFrame (int w, int h, const juce::String& title, bool isError = false)
    {
        w = juce::jmin (w, COLS - 2);
        h = juce::jmin (h, LINES - 2);
        const Frame f { (COLS - w) / 2, juce::jmax (1, (LINES - h) / 2 - 1), w, h };
        const Role body = isError ? error : dialog;
        fill (f.x, f.y, f.w, f.h, body);
        box (f.x + 1, f.y, f.w - 2, f.h, body, Line::doubled, title, isError ? error : dialogTitle);
        shadow (f.x, f.y, f.w, f.h);
        return f;
    }

    /** Draws a row of buttons and returns where each begins. */
    std::vector<int> buttons (const Frame& f, int y, const juce::StringArray& names, int focus, Role body)
    {
        int total = 0;
        for (const auto& n : names) total += n.length() + 6;
        int x = f.x + (f.w - total + 2) / 2;
        std::vector<int> at;
        for (int i = 0; i < names.size(); ++i)
        {
            at.push_back (x);
            put (x, y, (i == 0 ? "[< " : "[ ") + names[i] + (i == 0 ? " >]" : " ]"),
                 i == focus ? dialogFocus : body);
            x += names[i].length() + (i == 0 ? 8 : 6);
        }
        at.push_back (x);
        return at;
    }

    int clickedButton (const std::vector<int>& at, int x)
    {
        for (size_t i = 0; i + 1 < at.size(); ++i)
            if (x >= at[i] && x < at[i + 1] - 1) return (int) i;
        return -1;
    }
}

int ask (const juce::String& title, const juce::String& text, const juce::StringArray& names)
{
    int longest = title.length() + 6;
    for (const auto& l : juce::StringArray::fromLines (text)) longest = juce::jmax (longest, l.length());
    int row = 4;
    for (const auto& n : names) row += n.length() + 6;
    const int w = juce::jlimit (30, juce::jmin (72, COLS - 4), juce::jmax (longest + 8, row + 4));
    const auto lines = wrap (text, w - 8);
    int focus = 0;

    for (;;)
    {
        const auto f = openFrame (w, juce::jmin (lines.size(), LINES - 9) + 5, title);
        for (int i = 0; i < lines.size() && i < f.h - 5; ++i) put (f.x + 4, f.y + 1 + i, lines[i], dialog);
        const auto at = buttons (f, f.y + f.h - 3, names, focus, dialog);

        const auto e = wait();
        if (e.key == escape) return -1;
        if (e.key == enter || e.key == ' ') return focus;
        if (e.key == left || e.key == backTab) focus = (focus + names.size() - 1) % names.size();
        if (e.key == right || e.key == tab)    focus = (focus + 1) % names.size();
        if (e.key == mouse && e.y == f.y + f.h - 3)
            if (const int b = clickedButton (at, e.x); b >= 0) return b;
    }
}

void message (const juce::String& title, const juce::String& text, bool isError)
{
    const int w = juce::jmin (76, COLS - 4);
    const auto lines = wrap (text, w - 8);
    int top = 0;
    for (;;)
    {
        const int shown = juce::jmin (lines.size(), LINES - 9);
        const auto f = openFrame (w, shown + 5, title, isError);
        for (int i = 0; i < shown; ++i) put (f.x + 4, f.y + 1 + i, lines[top + i], isError ? error : dialog);
        if (shown < lines.size())
            put (f.x + 4, f.y + f.h - 1, " arrows scroll ", isError ? error : dialogTitle);
        buttons (f, f.y + f.h - 3, { "OK" }, 0, isError ? error : dialog);
        const auto e = wait();
        const int limit = lines.size() - shown;
        if (e.key == down)          top = juce::jmin (limit, top + 1);
        else if (e.key == up)       top = juce::jmax (0, top - 1);
        else if (e.key == pageDown) top = juce::jmin (limit, top + shown);
        else if (e.key == pageUp)   top = juce::jmax (0, top - shown);
        else if (e.key != resized)  return;
    }
}

bool form (const juce::String& title, std::vector<Item>& items, const juce::String& note,
           const juce::String& okText)
{
    int labelW = 0, fieldW = 0;
    for (const auto& i : items)
    {
        labelW = juce::jmax (labelW, i.label.length());
        int need = i.width;
        for (const auto& o : i.options) need = juce::jmax (need, o.length() + 4);
        fieldW = juce::jmax (fieldW, need);
    }
    const int w = juce::jlimit (36, juce::jmin (76, COLS - 4), labelW + fieldW + 12);
    fieldW = w - labelW - 11;
    const auto notes = note.isEmpty() ? juce::StringArray() : wrap (note, w - 8);
    const int ok = (int) items.size(), cancel = ok + 1;
    int focus = 0;
    std::vector<char> fresh (items.size(), 1);            // typing replaces the old value

    auto step = [] (Item& i, int by)
    {
        if (i.kind == Item::choice && i.options.size() > 0)
            i.index = (i.index + by + i.options.size()) % i.options.size();
        else if (i.kind == Item::toggle)
            i.index = 1 - i.index;
        else if (i.kind == Item::number)
        {
            const double v = juce::jlimit (i.low, i.high, i.value.getDoubleValue() + by * i.step);
            i.value = i.step == std::floor (i.step) ? juce::String (juce::roundToInt (v))
                                                    : juce::String (v, 1);
        }
    };

    for (;;)
    {
        const auto f = openFrame (w, (int) items.size() + 5 + (notes.isEmpty() ? 0 : notes.size() + 1), title);
        for (int i = 0; i < notes.size(); ++i) put (f.x + 4, f.y + 1 + i, notes[i], dialog);
        const int first = f.y + 1 + (notes.isEmpty() ? 0 : notes.size() + 1);
        curs_set (0);
        for (int i = 0; i < (int) items.size(); ++i)
        {
            const auto& item = items[(size_t) i];
            const int y = first + i, x = f.x + 5 + labelW;
            put (f.x + 4, y, item.label, dialog);
            const Role r = i == focus ? dialogFocus : dialogField;
            if (item.kind == Item::toggle)
                put (x + 1, y, item.index != 0 ? "[x]" : "[ ]", i == focus ? dialogFocus : dialog);
            else if (item.kind == Item::choice)
                field (x + 1, y, fieldW, "< " + item.options[item.index] + " >", r);
            else
            {
                // Keep the end in view, where the typing happens.
                const int skip = juce::jmax (0, item.value.length() - fieldW + 1);
                field (x + 1, y, fieldW, item.value.substring (skip), r);
                if (i == focus) { move (y, x + 1 + item.value.length() - skip); curs_set (1); }
            }
        }
        const int by = f.y + f.h - 3;
        const auto at = buttons (f, by, { okText, "Cancel" }, focus - ok, dialog);
        if (focus < ok && items[(size_t) focus].kind <= Item::number)
        {
            const auto& item = items[(size_t) focus];
            move (first + focus, f.x + 6 + labelW + juce::jmin (item.value.length(), fieldW - 1));
        }

        const auto e = wait();
        curs_set (0);
        const int count = cancel + 1;
        if (e.key == escape) return false;
        if (e.key == tab || e.key == down)  { focus = (focus + 1) % count; continue; }
        if (e.key == backTab || e.key == up) { focus = (focus + count - 1) % count; continue; }
        if (e.key == enter) return focus != cancel;
        if (e.key == mouse)
        {
            if (e.y == by)
            {
                const int b = clickedButton (at, e.x);
                if (b >= 0) return b == 0;
            }
            else if (e.y >= first && e.y < first + ok)
            {
                focus = e.y - first;
                if (items[(size_t) focus].kind >= Item::choice) step (items[(size_t) focus], 1);
            }
            continue;
        }
        if (focus >= ok)
        {
            if (e.key == ' ') return focus == ok;
            if (e.key == left || e.key == right) focus = focus == ok ? cancel : ok;
            continue;
        }

        auto& item = items[(size_t) focus];
        if (e.key == left)  { step (item, -1); continue; }
        if (e.key == right) { step (item, 1); continue; }
        if (e.key == ' ' && item.kind >= Item::choice) { step (item, 1); continue; }
        if (item.kind <= Item::number)
        {
            if (e.key == backspace) { item.value = item.value.dropLastCharacters (1); fresh[(size_t) focus] = 0; }
            else if (e.key >= 32 && e.key < 1000)
            {
                const auto c = juce::String::charToString ((juce::juce_wchar) e.key);
                if (item.kind == Item::number && ! juce::String ("0123456789.").contains (c)) continue;
                if (std::exchange (fresh[(size_t) focus], 0) != 0 && item.kind == Item::number) item.value.clear();
                item.value << c;
            }
        }
    }
}

int list (const juce::String& title, int count, int selected,
          const std::function<juce::String (int)>& row, const juce::String& note)
{
    if (count == 0) return -1;
    int w = juce::jmax (30, note.length() + 8);
    for (int i = 0; i < count; ++i) w = juce::jmax (w, row (i).length() + 10);
    w = juce::jmin (w, juce::jmin (74, COLS - 4));
    selected = juce::jlimit (0, count - 1, selected);
    int top = 0;
    for (;;)
    {
        const int shown = juce::jmin (count, LINES - 8);
        top = juce::jlimit (juce::jmax (0, selected - shown + 1), selected, top);
        const auto f = openFrame (w, shown + 2 + (note.isEmpty() ? 0 : 1), title);
        for (int i = 0; i < shown; ++i)
            field (f.x + 3, f.y + 1 + i, f.w - 6, " " + row (top + i),
                   top + i == selected ? dialogFocus : dialog);
        if (note.isNotEmpty()) put (f.x + 4, f.y + 1 + shown, note, dialogTitle);

        const auto e = wait();
        switch (e.key)
        {
            case up:       selected = juce::jmax (0, selected - 1); break;
            case down:     selected = juce::jmin (count - 1, selected + 1); break;
            case pageUp:   selected = juce::jmax (0, selected - shown); break;
            case pageDown: selected = juce::jmin (count - 1, selected + shown); break;
            case home:     selected = 0; break;
            case end:      selected = count - 1; break;
            case enter:    return selected;
            case escape:   return -1;
            case mouse:
                if (e.y > f.y && e.y <= f.y + shown && e.x >= f.x && e.x < f.x + f.w)
                {
                    const int hit = top + e.y - f.y - 1;
                    if (hit == selected) return hit;
                    selected = hit;
                }
                break;
            default: break;
        }
    }
}

juce::File chooseFile (const juce::String& title, const juce::File& start,
                       const juce::String& wildcard, const juce::String& saveName)
{
    auto dir = start.isDirectory() ? start : start.getParentDirectory();
    if (! dir.isDirectory()) dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    const bool saving = saveName.isNotEmpty();

    for (;;)
    {
        juce::Array<juce::File> entries;
        auto dirs  = dir.findChildFiles (juce::File::findDirectories | juce::File::ignoreHiddenFiles, false);
        auto files = dir.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false, wildcard);
        dirs.sort();
        files.sort();
        const int up = dir.isRoot() ? 0 : 1, here = saving ? 1 : 0;
        const int total = here + up + dirs.size() + files.size();

        const int pick = list (title, juce::jmax (1, total), here,
            [&] (int i) -> juce::String
            {
                if (total == 0) return "(nothing here)";
                if (saving && i == 0) return "<Save here under a name...>";
                i -= here;
                if (up && i == 0) return "/..";
                i -= up;
                if (i < dirs.size()) return "/" + dirs[i].getFileName();
                return " " + files[i - dirs.size()].getFileName();
            },
            dir.getFullPathName().length() > 60 ? "..." + dir.getFullPathName().getLastCharacters (57)
                                                : dir.getFullPathName());
        if (pick < 0) return {};
        if (total == 0) continue;
        int i = pick;
        juce::File target;
        if (saving && i == 0)
        {
            std::vector<Item> items { { Item::text, "Name", saveName } };
            items[0].width = 36;
            if (! form (title, items, {}, "Save")) continue;
            if (items[0].value.trim().isEmpty()) continue;
            target = dir.getChildFile (items[0].value.trim());
            const auto extension = wildcard.fromLastOccurrenceOf ("*", false, false);
            if (target.getFileExtension().isEmpty()) target = target.withFileExtension (extension);
        }
        else
        {
            i -= here;
            if (up && i == 0) { dir = dir.getParentDirectory(); continue; }
            i -= up;
            if (i < dirs.size()) { dir = dirs[i]; continue; }
            target = files[i - dirs.size()];
        }
        if (saving && target.existsAsFile()
            && ask ("Replace?", target.getFileName() + " exists already.", { "Replace", "Cancel" }) != 0)
            continue;
        return target;
    }
}

} // namespace term
