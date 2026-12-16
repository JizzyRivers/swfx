// SPDX-License-Identifier: GPL-3.0-only
// SwfX: a file explorer in three old computer looks, and the player, inside a CRT monitor.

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
    int look = 0;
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
    float wheelWas = 0;

    // the screen opening of the monitor picture
    float x = 128, y = 40, w = 1024, h = 592;
    int rows = 14;

    Home()
    {
        look = parseInt(Save::get("look", "0"));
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
        problem = Swf::open(path) ? "" : "COULD NOT OPEN " + path;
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
        if (Swf::isOpen())
        {
            if (Input::keyPressed("Tab")) Swf::close();
            else Swf::update(dt);
            return;
        }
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
        if (control && Input::keyPressed("T")) { look = (look + 1) % looks.length(); Save::set("look", "" + look); }
        if (control && Input::keyPressed("C")) { crt = !crt; Save::set("crt", crt ? "1" : "0"); }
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

    Vec2 area() { return crt ? Vec2(x, y) : Vec2(128, 64); }

    void draw(Canvas@ c)
    {
        c.design(1280, 720);
        c.rect(0, 0, 1280, 720, Black);
        if (Swf::isOpen())
        {
            if (crt) Swf::draw(c, x, y, w, h);
            else Swf::draw(c, 0, 0, 1280, 720);
        }
        else drawList(c);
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
        if (online(folder)) keys = "TYPE search   < > letter   ENTER open   BACKSPACE up   CTRL+G / X get all   * saved";
        if (query != "") keys = "SEARCH: " + query + "_    " + entries.length() + " found    ENTER open   BACKSPACE erase";
        c.text(font, keys, a.x + 16, a.y + h - 34, l.barInk);
        c.noClip();
    }
}
