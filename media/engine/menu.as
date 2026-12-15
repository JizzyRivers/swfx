// The engine's own menus: the pause menu, the loading screen and the error screen.
// The engine keeps what they do (the items, moving between them, choosing one); this file draws them, and says which
// item a mouse or finger is on.
// A game restyles them by changing this file. If it is missing or breaks, they are drawn as plain text.

Font@ big = Assets::font("engine:freesans.sfn", 34);
Font@ small = Assets::font("engine:freesans.sfn", 22);

// Over the paused screen: its title, then the items, the chosen one lit.
void drawPause(Canvas@ c, const string &in title, const array<string> &in items, int chosen)
{
    c.designHeight(720);
    float middle = c.width * 0.5f;
    c.rect(0, 0, c.width, 720, Color(0.02f, 0.03f, 0.06f, 0.75f));
    float high = 110 + float(items.length()) * 62;
    float top = (720 - high) * 0.5f;
    c.roundRect(middle - 200, top, 400, high, 18, Color(0.1f, 0.13f, 0.2f));
    c.text(small, title, middle, top + 26, Color(0.6f, 0.68f, 0.8f), AlignCenter);
    for (uint i = 0; i < items.length(); i++)
    {
        float y = top + 76 + float(i) * 62;
        bool lit = int(i) == chosen;
        if (lit) c.roundRect(middle - 176, y, 352, 52, 12, Color(0.22f, 0.45f, 0.9f));
        c.text(big, items[i], middle, y + 11, lit ? White : Color(0.75f, 0.8f, 0.88f), AlignCenter);
    }
}

// Which item is at x, y (720 high, width wide, as drawPause lays them out), or -1: for a mouse or a finger.
int pauseItemAt(float width, uint count, float x, float y)
{
    float middle = width * 0.5f;
    float top = (720 - (110 + float(count) * 62)) * 0.5f;
    if (x < middle - 176 || x > middle + 176) return -1;
    for (uint i = 0; i < count; i++)
    {
        float itemY = top + 76 + float(i) * 62;
        if (y >= itemY && y < itemY + 52) return int(i);
    }
    return -1;
}

// While a screen's assets arrive. Most screens open at once: nothing is shown for those, so it doesn't flicker.
void drawLoading(Canvas@ c, const string &in title, float seconds)
{
    if (seconds < 0.2f) return;
    c.designHeight(720);
    float middle = c.width * 0.5f;
    c.text(small, title, middle, 400, Color(0.6f, 0.68f, 0.8f), AlignCenter);
    float turn = seconds * 240;
    c.arc(middle, 330, 36, 7, turn, turn + 270, Color(0.27f, 0.55f, 0.96f));
}

// When a screen's script stops: what went wrong, and the items (try again, the main menu...).
void drawError(Canvas@ c, const string &in title, const string &in error, const array<string> &in items, int chosen)
{
    c.designHeight(720);
    c.rect(0, 0, c.width, 720, Color(0.16f, 0.04f, 0.06f));
    c.text(big, "This screen stopped", 80, 130);
    c.text(small, title, 80, 180, Color(1, 0.7f, 0.7f));
    c.paragraph(small, error, 80, 240, c.width - 160, Color(1, 0.9f, 0.85f));
    for (uint i = 0; i < items.length(); i++)
    {
        float y = 440 + float(i) * 62;
        if (int(i) == chosen) c.roundRect(70, y, 320, 52, 12, Color(0.8f, 0.25f, 0.28f));
        c.text(big, items[i], 94, y + 11);
    }
}

// The same for drawError's items.
int errorItemAt(float width, uint count, float x, float y)
{
    if (x < 70 || x > 390) return -1;
    for (uint i = 0; i < count; i++)
    {
        float itemY = 440 + float(i) * 62;
        if (y >= itemY && y < itemY + 52) return int(i);
    }
    return -1;
}
