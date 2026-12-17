// SPDX-License-Identifier: GPL-3.0-only
// SwfX: a file explorer in three old computer looks and an old console dashboard one, and the player, inside a
// CRT monitor.

class Skin
{
    Color back, bar, ink, barInk, pick, pickInk;
    Skin(Color a, Color b, Color c, Color d, Color e, Color f) { back = a; bar = b; ink = c; barInk = d; pick = e; pickInk = f; }
}

class Home : Screen
{
    Font@ font = Assets::font("engine:freesans.sfn", 24);
    Font@ big = Assets::font("engine:freesans.sfn", 34);
    Texture@ monitor = Assets::texture("asset:crt.png");
    array<Skin@> looks = {
        // Amiga Workbench, Commodore 64, green screen
        Skin(Color(0, 0.33f, 0.67f), White, White, Color(0, 0, 0.13f), Color(1, 0.53f, 0), Color(0, 0, 0.13f)),
        Skin(Color(0.21f, 0.16f, 0.49f), Color(0.61f, 0.56f, 0.93f), Color(0.61f, 0.56f, 0.93f), Color(0.21f, 0.16f, 0.49f), Color(0.61f, 0.56f, 0.93f), Color(0.21f, 0.16f, 0.49f)),
        Skin(Color(0.01f, 0.09f, 0.04f), Color(0.22f, 0.88f, 0.44f), Color(0.22f, 0.88f, 0.44f), Color(0.01f, 0.09f, 0.04f), Color(0.22f, 0.88f, 0.44f), Color(0.01f, 0.09f, 0.04f))
    };
    int look = 0;             // looks.length() is the dashboard
    bool xbox = App::platform == "Original Xbox";
    float clock = 0;          // for what moves on the dashboard
    bool crt = true;
    string folder;
    array<string> entries;    // what the list shows: all of the folder, or what matches the search
    array<string> all;        // the folder, folders first then by name
    array<string> names;      // all's names in lower case
    string query;             // what has been typed
    int chosen = 0;
    int top = 0;
    string note;      // about the one chosen
    int noteFor = -1;
    string problem;
    float noticeLeft = 0;     // seconds the open one's notice stays up
    float wheelWas = 0;
    bool picking = false;     // the controls menu is up
    int pick = 0;             // its row: 0 is automatic, then the schemes
    string pickFor;           // the SWF's name, which the choice is saved under

    // the screen opening of the monitor picture
    float x = 128, y = 40, w = 1024, h = 592;
    int rows = 14;

    Home()
    {
        look = parseInt(Save::get("look", xbox ? "" + looks.length() : "0"));
        crt = Save::get("crt", "1") == "1";
        openFolder(Save::get("folder", ""));
        // a remembered folder that has since gone
        if (folder != "" && !online(folder) && entries.length() == 0) openFolder("");
        array<string>@ args = System::arguments;
        if (args.length() > 0) play(args[0]);
    }

    bool online(const string &in path) { return path.substr(0, 4) == "http"; }

    // where to put the cursor once a library folder arrives
    string wanted;

    void openFolder(const string &in path, const string &in select = "")
    {
        problem = "";
        if (online(path))
        {
            wanted = select;
            Swf::netOpen(path);     // arrived() follows
            return;
        }
        Swf::netCancel();
        arrived(path, select);
        Save::set("folder", path);
    }

    void arrived(const string &in path, const string &in select)
    {
        folder = path;
        sortFolder(Swf::list(path));
        query = "";
        entries = all;
        chosen = 0;
        top = 0;
        noteFor = -1;
        for (uint i = 0; i < entries.length(); i++)
            if (entries[i] == select) chosen = i;
    }

    string shown(const string &in e) { return folder == "" && !online(e) ? e : Swf::label(e); }

    string lower(const string &in text)
    {
        string low = text;
        for (uint i = 0; i < low.length(); i++)
            if (low[i] >= 65 && low[i] <= 90) low[i] += 32;
        return low;
    }

    // folders first, then by name whatever its case; the drives stay as they come
    void sortFolder(const array<string> &in found)
    {
        array<string> order;
        for (uint i = 0; i < found.length(); i++)
        {
            string key = folder == "" ? "" : (isFolder(found[i]) ? "0" : "1") + lower(shown(found[i]));
            order.insertLast(key + "\n" + formatInt(i, "0", 6));
        }
        if (folder != "") order.sortAsc();
        all.resize(0);
        names.resize(0);
        for (uint i = 0; i < order.length(); i++)
        {
            string e = found[parseInt(order[i].substr(order[i].length() - 6))];
            all.insertLast(e);
            names.insertLast(lower(shown(e)));
        }
    }

    // keep what has the search in its name, those starting with it first
    void search(const string &in text)
    {
        query = text;
        string want = lower(text);
        if (want == "") entries = all;
        else
        {
            entries.resize(0);
            array<string> later;
            for (uint i = 0; i < all.length(); i++)
            {
                int at = names[i].findFirst(want);
                if (at == 0) entries.insertLast(all[i]);
                else if (at > 0) later.insertLast(all[i]);
            }
            for (uint i = 0; i < later.length(); i++) entries.insertLast(later[i]);
        }
        chosen = 0;
        top = 0;
        note = "";
        noteFor = -1;
    }

    // which jump group an entry is in: folders apart from files, then its first letter, digits together
    string group(int i)
    {
        string e = entries[i];
        string n = lower(shown(e));
        uint8 ch = n.length() > 0 ? n[0] : 0;
        string letter = ch >= 97 && ch <= 122 ? n.substr(0, 1) : ch >= 48 && ch <= 57 ? "0" : "#";
        return (isFolder(e) ? "d" : "f") + letter;
    }

    // to the first of the next group, or back to the first of this one, then of the one before
    void jump(int way)
    {
        int count = int(entries.length());
        if (count == 0) return;
        if (way > 0)
        {
            string here = group(chosen);
            int i = chosen + 1;
            while (i < count && group(i) == here) i++;
            if (i < count) chosen = i;
        }
        else
        {
            if (chosen > 0 && group(chosen - 1) != group(chosen)) chosen--;
            string here = group(chosen);
            while (chosen > 0 && group(chosen - 1) == here) chosen--;
        }
        top = chosen;     // the new letter at the top
    }

    void onText(const string &in text)
    {
        if (Swf::isOpen() || Swf::netBusy()) return;
        if (query == "" && text == " ") return;
        search(query + text);
    }

    bool isFolder(const string &in e) { return e.substr(e.length() - 1) == "/"; }

    void play(const string &in path)
    {
        noticeLeft = 6;
        problem = "";
        picking = false;
        Swf::scheme = parseInt(Save::get("pad:" + Swf::label(path), "-1"));
        if (Swf::open(path)) return;
        string why = Swf::warning(path);
        problem = why != "" ? why : "COULD NOT OPEN " + path;
    }

    void activate()
    {
        if (chosen >= int(entries.length())) return;
        string e = entries[chosen];
        if (isFolder(e)) openFolder(e);
        else if (!online(e)) play(e);
        else if (Swf::cached(e) != "") play(Swf::cached(e));
        else Swf::netGet(e);
    }

    void up()
    {
        if (folder != "") openFolder(Swf::parent(folder), folder);
    }

    void update(float dt)
    {
        clock += dt;
        int pad = Swf::shortcut();
        bool ask = (pad & 4) != 0 || (Input::key("Control") && Input::keyPressed("K"));
        if (picking) { updatePick(ask); return; }
        if (Swf::isOpen())
        {
            if (Input::keyPressed("Tab")) Swf::close();
            else if (ask) openPick(Swf::title());
            else Swf::update(dt);
            noticeLeft -= dt;
            return;
        }
        if (ask && chosen < int(entries.length()) && !isFolder(entries[chosen])) { openPick(Swf::label(entries[chosen])); return; }
        int event = Swf::netPoll();
        if (event == 1)
        {
            arrived(Swf::netResult(), wanted);
            return;
        }
        if (event == 2)
        {
            noteFor = -1;
            play(Swf::netResult());
            return;
        }
        if (Swf::netBusy())
        {
            if (Input::pressed("cancel")) Swf::netCancel();
            return;
        }
        // W A S D and Space are also actions: while they are being typed they only type
        bool control = Input::key("Control");
        if (online(folder) && ((control && Input::keyPressed("G")) || (Input::pressed("alternate") && !Input::key("Shift")))) Swf::netGetAll();
        if (Input::repeated("down") && !Input::key("S")) chosen++;
        if (Input::repeated("up") && !Input::key("W")) chosen--;
        if (Input::repeated("right") && !Input::key("D")) jump(1);
        if (Input::repeated("left") && !Input::key("A")) jump(-1);
        chosen -= int((Input::wheel - wheelWas) * 3);
        wheelWas = Input::wheel;
        chosen = int(max(0.0f, min(float(chosen), float(entries.length()) - 1)));
        top = int(max(min(float(top), float(chosen)), float(chosen - rows + 1)));
        if (Input::pressed("accept") && !Input::key("Space")) activate();
        if (Input::repeated("cancel"))
        {
            if (query == "")
            {
                if (Input::pressed("cancel")) up();     // held to erase, it stops at an empty search
            }
            else if (Input::key("Backspace"))
            {
                // one character, which may be more than one byte
                uint end = query.length() - 1;
                while (end > 0 && (query[end] & 0xC0) == 0x80) end--;
                search(query.substr(0, end));
            }
            else search("");
        }
        if ((control && Input::keyPressed("T")) || (pad & 1) != 0) { look = (look + 1) % (looks.length() + 1); Save::set("look", "" + look); }
        if ((control && Input::keyPressed("C")) || (pad & 2) != 0) { crt = !crt; Save::set("crt", crt ? "1" : "0"); }
        if (Input::mousePressed(0))
        {
            Vec2 m = Input::mouse;
            Vec2 a = area();
            int row = int(floor((m.y - (a.y + 52)) / 34.0f));
            if (row >= 0 && row < rows && m.x > a.x && m.x < a.x + 700 && top + row < int(entries.length()))
            {
                if (chosen == top + row) activate();
                else chosen = top + row;
            }
            else if (m.y > a.y && m.y < a.y + 52) up();
        }
        if (noteFor != chosen && chosen < int(entries.length()))
        {
            noteFor = chosen;
            string e = entries[chosen];
            string file = online(e) ? Swf::cached(e) : e;
            note = isFolder(e) || file == "" ? "" : Swf::warning(file);
        }
    }

    void openPick(const string &in name)
    {
        pickFor = name;
        pick = parseInt(Save::get("pad:" + name, "-1")) + 1;
        picking = true;
        Swf::hold();
    }

    void updatePick(bool close)
    {
        int rowsThere = Swf::schemeCount() + 1;
        if (Input::repeated("down")) pick = (pick + 1) % rowsThere;
        if (Input::repeated("up")) pick = (pick + rowsThere - 1) % rowsThere;
        if (Input::pressed("accept"))
        {
            Save::set("pad:" + pickFor, "" + (pick - 1));
            Swf::scheme = pick - 1;
            close = true;
        }
        if (close || Input::pressed("cancel")) { picking = false; Swf::hold(); }
    }

    void drawPick(Canvas@ c)
    {
        Vec2 a = area();
        int count = Swf::schemeCount() + 1;
        float tall = 150 + count * 38, px = a.x + 132, py = a.y + (h - tall) / 2;
        c.roundRect(px - 3, py - 3, 766, tall + 6, 18, Color(0.55f, 0.85f, 0.05f));
        c.roundRect(px, py, 760, tall, 16, Color(0, 0.05f, 0));
        c.text(big, "LOAD SCHEME", px + 24, py + 10, Color(0.75f, 1, 0.15f));
        c.text(font, pickFor, px + 290, py + 18, Color(0.86f, 1, 0.66f));
        for (int i = 0; i < count; i++)
        {
            float line = py + 60 + i * 38;
            bool here = i == pick;
            if (here) c.roundRect(px + 16, line, 728, 34, 17, Color(0.62f, 0.9f, 0.08f));
            string name = i > 0 ? Swf::schemeName(i - 1) : Swf::isOpen() ? "automatic (" + Swf::schemeName(Swf::schemeInUse()) + " now)" : "automatic";
            c.text(font, name, px + 40, line + 5, here ? Color(0, 0.08f, 0) : Color(0.86f, 1, 0.66f));
        }
        string about = pick > 0 ? Swf::schemeAbout(pick - 1) : "Goes by the keys the game asks about.";
        c.paragraph(font, about, px + 24, py + tall - 84, 712, Color(0.86f, 1, 0.66f));
        c.text(font, "A use this    B back    BACK leaves the game", px + 24, py + tall - 32, Color(0.55f, 0.85f, 0.05f));
    }

    // the mouse, when a pad is moving it
    void drawPointer(Canvas@ c)
    {
        Vec2 p = Swf::pointer();
        array<Vec2> shape = { p, Vec2(p.x, p.y + 24), Vec2(p.x + 6, p.y + 18), Vec2(p.x + 11, p.y + 28), Vec2(p.x + 16, p.y + 25), Vec2(p.x + 11, p.y + 16), Vec2(p.x + 19, p.y + 16) };
        c.polygon(shape, White);
        c.polygonLine(shape, 2, Color(0, 0, 0));
    }

    Vec2 area() { return crt ? Vec2(x, y) : Vec2(128, 64); }

    void draw(Canvas@ c)
    {
        c.design(1280, 720);
        c.rect(0, 0, 1280, 720, Black);
        if (Swf::isOpen())
        {
            if (crt) Swf::draw(c, x, y, w, h);
            else Swf::draw(c, 0, 0, 1280, 720);
            string why = noticeLeft > 0 ? Swf::notice() : "";
            if (why != "")
            {
                Vec2 a = area();
                c.rect(a.x + 40, a.y + 24, w - 80, 80, Color(0, 0, 0.13f));
                c.paragraph(font, why + (xbox ? "\nBACK to leave, BLACK for controls" : "\nTAB or BACK to leave"), a.x + 60, a.y + 36, w - 120, White);
            }
        }
        else if (look == int(looks.length())) drawDash(c);
        else drawList(c);
        if (picking) drawPick(c);
        else if (Swf::isOpen() && (xbox || Input::usingPad)) drawPointer(c);
        if (crt) c.image(monitor, 0, 0, 1280, 720);
    }

    void drawList(Canvas@ c)
    {
        Skin@ l = looks[look];
        Vec2 a = area();
        c.clip(a.x, a.y, w, h);
        c.rect(a.x, a.y, w, h, l.back);
        c.rect(a.x, a.y, w, 44, l.bar);
        c.text(big, "SwfX", a.x + 16, a.y + 2, l.barInk);
        string place = folder == "" ? "DRIVES" : online(folder) ? "LIBRARY: " + Swf::label(folder) : folder;
        c.text(font, place, a.x + 130, a.y + 9, l.barInk);
        for (int i = 0; i < rows && top + i < int(entries.length()); i++)
        {
            string e = entries[top + i];
            float line = a.y + 52 + i * 34;
            bool here = top + i == chosen;
            if (here) c.rect(a.x + 8, line, 690, 32, l.pick);
            Color ink = here ? l.pickInk : l.ink;
            c.text(font, isFolder(e) ? "DIR" : "SWF", a.x + 18, line + 2, ink);
            c.text(font, shown(e), a.x + 80, line + 2, ink);
            if (online(e) && !isFolder(e) && Swf::cached(e) != "") c.text(font, "*", a.x + 672, line + 2, ink);
        }
        c.rect(a.x + 706, a.y + 52, 2, 476, l.ink);
        if (chosen < int(entries.length())) c.paragraph(font, Swf::label(entries[chosen]), a.x + 724, a.y + 60, 280, l.ink);
        if (note != "") c.paragraph(font, note, a.x + 724, a.y + 200, 280, l.pick);
        if (problem != "") c.paragraph(font, problem, a.x + 724, a.y + 320, 280, l.pick);
        string net = Swf::netStatus();
        if (net != "") c.paragraph(font, net + (Swf::netBusy() ? "\nBACKSPACE stops" : ""), a.x + 724, a.y + 400, 280, l.pick);
        c.rect(a.x, a.y + h - 40, w, 40, l.bar);
        string keys = "TYPE search   < > letter   ENTER open   CTRL+T look   CTRL+C monitor   TAB leaves a game";
        if (xbox || Input::usingPad) keys = "A open  B up  < > letter  Y look  WHITE monitor  BLACK controls  BACK leaves a game";
        if (online(folder) && (xbox || Input::usingPad)) keys = "A open   B up   < > letter   X get all   Y look   * saved";
        else if (online(folder)) keys = "TYPE search   < > letter   ENTER open   BACKSPACE up   CTRL+G / X get all   * saved";
        if (query != "") keys = "SEARCH: " + query + "_    " + entries.length() + " found    ENTER open   BACKSPACE erase";
        c.text(font, keys, a.x + 16, a.y + h - 34, l.barInk);
        c.noClip();
    }

    // ---------------------------------------------------------------- the dashboard look

    // a pad button and what it does; returns where the next one goes
    float prompt(Canvas@ c, float px, float py, const string &in key, const Color &in face, const string &in what)
    {
        float wide = key.length() > 1 ? 30 + key.length() * 11 : 28;
        c.roundRect(px, py, wide, 28, 14, face);
        c.text(font, key, px + wide / 2, py + 2, Color(0, 0.05f, 0), AlignCenter);
        return px + wide + 8 + c.text(font, what, px + wide + 8, py + 2, Color(0.8f, 0.95f, 0.65f)) + 22;
    }

    void drawDash(Canvas@ c)
    {
        Vec2 a = area();
        Color lime(0.62f, 0.9f, 0.08f), pale(0.86f, 1, 0.66f), moss(0.3f, 0.52f, 0.05f), deep(0.05f, 0.13f, 0.01f);
        float beat = 0.5f + 0.5f * sin(clock * 1.7f);
        c.clip(a.x, a.y, w, h);
        c.gradient(a.x, a.y, w, h, Color(0, 0.02f, 0), Color(0.03f, 0.11f, 0));

        // the orb: a light inside a turning cage
        float ox = a.x + 866, oy = a.y + 178;
        c.blend = BlendAdd;
        c.glow(ox, oy, 250 + beat * 14, Color(0.12f, 0.3f, 0.01f));
        c.glow(ox, oy, 105 + beat * 8, Color(0.45f, 0.75f, 0.05f));
        c.glow(ox - 18, oy - 20, 40, Color(0.7f, 0.9f, 0.4f));
        c.blend = BlendAlpha;
        for (int i = 0; i < 4; i++)
        {
            float turn = clock * 0.5f + i * 0.785398f;
            c.ellipseLine(ox, oy, 3 + 93 * abs(cos(turn)), 96, 2, Color(0.55f, 0.85f, 0.05f, 0.45f));
        }
        c.ellipseLine(ox, oy, 96, 30, 2, Color(0.55f, 0.85f, 0.05f, 0.45f));
        c.ring(ox, oy, 97, 4, lime);
        // the arms that run from the list to it
        c.line(a.x + 714, a.y + 52, a.x + 770, a.y + 110, 3, moss);
        c.line(a.x + 714, a.y + 420, a.x + 790, a.y + 250, 3, moss);
        c.circle(a.x + 714, a.y + 52, 5, lime);
        c.circle(a.x + 714, a.y + 420, 5, lime);

        c.text(big, "SwfX", a.x + 20, a.y + 4, Color(0.75f, 1, 0.15f));
        string place = folder == "" ? "DRIVES" : online(folder) ? "LIBRARY: " + Swf::label(folder) : folder;
        c.text(font, place, a.x + 132, a.y + 11, pale);
        c.line(a.x + 14, a.y + 46, a.x + 700, a.y + 46, 2, moss);

        for (int i = 0; i < rows && top + i < int(entries.length()); i++)
        {
            string e = entries[top + i];
            float line = a.y + 52 + i * 34;
            bool here = top + i == chosen;
            c.roundRect(a.x + 16, line + 1, 682, 30, 15, here ? lime : Color(deep.r, deep.g, deep.b, 0.82f));
            c.circle(a.x + 34, line + 16, here ? 9 : 6, here ? Color(0, 0.08f, 0) : isFolder(e) ? lime : moss);
            Color ink = here ? Color(0, 0.08f, 0) : pale;
            c.text(font, shown(e), a.x + 56, line + 4, ink);
            if (online(e) && !isFolder(e) && Swf::cached(e) != "") c.text(font, "*", a.x + 676, line + 4, ink);
        }
        if (entries.length() == 0) c.text(font, "nothing here", a.x + 56, a.y + 60, moss);

        if (chosen < int(entries.length())) c.paragraph(font, Swf::label(entries[chosen]), a.x + 734, a.y + 292, 264, pale, AlignCenter);
        string say = problem != "" ? problem : note;
        if (say != "") c.paragraph(font, say, a.x + 734, a.y + 368, 264, lime, AlignCenter);
        string net = Swf::netStatus();
        if (net != "") c.paragraph(font, net + (Swf::netBusy() ? "\nB stops" : ""), a.x + 734, a.y + 448, 264, lime, AlignCenter);

        float py = a.y + h - 36, px = a.x + 24;
        c.line(a.x + 14, py - 8, a.x + w - 14, py - 8, 2, moss);
        if (query != "") { c.text(font, "SEARCH: " + query + "_    " + entries.length() + " found", px, py, pale); c.noClip(); return; }
        px = prompt(c, px, py, "A", Color(0.45f, 0.8f, 0.12f), "open");
        px = prompt(c, px, py, "B", Color(0.85f, 0.2f, 0.16f), "up");
        if (online(folder)) px = prompt(c, px, py, "X", Color(0.2f, 0.45f, 0.9f), "get all");
        px = prompt(c, px, py, "Y", Color(0.95f, 0.75f, 0.1f), "look");
        px = prompt(c, px, py, "WHITE", Color(0.88f, 0.88f, 0.84f), "monitor");
        px = prompt(c, px, py, "< >", moss, "letter");
        px = prompt(c, px, py, "BLACK", Color(0.55f, 0.55f, 0.6f), "controls");
        c.noClip();
    }
}
