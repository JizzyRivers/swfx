// Cutscenes, as keys on a timeline: #include "engine:cutscene.as"
//
// A Cutscene plays keys at times: where the camera is and looks, where actors stand and face, what they play, words
// said under the picture, sounds, fades, black bars, and marks the game is told of. Between keys of the camera or of an
// actor's place it goes smoothly through them; each key says how it is come to: "smooth" (a curve through all of them),
// "ease" (slowing into it), "line" or "cut" (there at once). Seeking goes to any moment, its actors' animations too, as
// a timeline is scrubbed; skipping goes to the end.
//
//     Cutscene scene;
//     scene.actor("robot", robot);
//     scene.fade(0, 1, Color(0, 0, 0, 0));                       // in from black: start black with fade(0, 0, black)
//     scene.bars(0, 0.8f, 1);
//     scene.camera(0, Vec3(0, 2, 8), Vec3(0, 1, 0));
//     scene.camera(4, Vec3(3, 1.5f, 3), Vec3(0, 1.2f, 0), 40, "ease");
//     scene.move(0, "robot", Vec3(-4, 0, 0), 90);
//     scene.move(3, "robot", Vec3(0, 0, 0), 90);
//     scene.animate(0, "robot", "walk");
//     scene.animate(3, "robot", "wave", false);
//     scene.say(3, 2.5f, "Robot", "Hello there.");
//     scene.sound(3, "shared:sound/bell.wav");
//     scene.mark(5, "done");
//     scene.play();
//     ...each update: scene.update(dt);   in draw, after Space::draw:  scene.draw(c, font);
//
// While it plays it sets Space's camera each update. It can be kept as JSON: text(), read(text), load(name); actors are
// kept by name, and the game says which entity each is, before or after.

class CutKey
{
    float at;                 // seconds into it
    string kind;              // camera, move, animate, say, sound, fade, bars, mark
    string actor;             // of move and animate
    string ease = "smooth";   // of camera and move: how it is come to
    Vec3 from;                // camera: where it is; move: where the actor stands
    Vec3 to;                  // camera: what it looks at
    float angle = 60;         // camera: degrees it sees from top to bottom; move: degrees the actor faces, about up
    string name;              // animate: the animation; sound: the sound; mark: the mark; say: the words
    string who;               // say: who says them
    bool loop = true;         // animate
    float seconds = 0;        // say: how long they stay; fade, bars: how long it takes; animate: the change
    Color color;              // fade: what it fades to, its alpha how much
    float amount = 1;         // bars: 0 to 1; sound: its volume
}

funcdef void CutsceneHeard(const string &in mark);

class Cutscene
{
    array<CutKey@> keys;          // in time order
    float time = 0;
    float speed = 1;
    bool playing = false;
    bool ended = false;           // it has come to its end since it was played
    CutsceneHeard@ heard;         // told of each mark passed
    array<string> heardNow;       // the marks passed in the last update
    private array<string> actorNames;
    private array<Entity@> actorEntities;
    private bool aimed = false;

    // Which entity an actor is.
    void actor(const string &in name, Entity@ entity)
    {
        int at = actorNames.find(name);
        if (at < 0)
        {
            actorNames.insertLast(name);
            actorEntities.insertLast(entity);
        }
        else
            @actorEntities[at] = entity;
    }

    Entity@ actorEntity(const string &in name)
    {
        int at = actorNames.find(name);
        return at < 0 ? null : actorEntities[at];
    }

    CutKey@ camera(float at, const Vec3 &in from, const Vec3 &in to, float angle = 60, const string &in ease = "smooth")
    {
        CutKey k;
        k.kind = "camera";
        k.from = from;
        k.to = to;
        k.angle = angle;
        k.ease = ease;
        return put(at, k);
    }

    // Where an actor stands, and the degrees it faces about up: 0 along +z, 90 along +x.
    CutKey@ move(float at, const string &in actor, const Vec3 &in place, float facing, const string &in ease = "smooth")
    {
        CutKey k;
        k.kind = "move";
        k.actor = actor;
        k.from = place;
        k.angle = facing;
        k.ease = ease;
        return put(at, k);
    }

    CutKey@ animate(float at, const string &in actor, const string &in animation, bool loop = true, float change = 0.25f)
    {
        CutKey k;
        k.kind = "animate";
        k.actor = actor;
        k.name = animation;
        k.loop = loop;
        k.seconds = change;
        return put(at, k);
    }

    CutKey@ say(float at, float seconds, const string &in who, const string &in words)
    {
        CutKey k;
        k.kind = "say";
        k.seconds = seconds;
        k.who = who;
        k.name = words;
        return put(at, k);
    }

    CutKey@ sound(float at, const string &in name, float volume = 1)
    {
        CutKey k;
        k.kind = "sound";
        k.name = name;
        k.amount = volume;
        Assets::sound(name);   // loaded now, ready by then
        return put(at, k);
    }

    // Over the picture, toward a colour, its alpha how much: Color(0, 0, 0, 1) to black, Color(0, 0, 0, 0) back.
    CutKey@ fade(float at, float seconds, const Color &in to)
    {
        CutKey k;
        k.kind = "fade";
        k.seconds = seconds;
        k.color = to;
        return put(at, k);
    }

    // Black bars above and below, 0 to 1.
    CutKey@ bars(float at, float seconds, float amount)
    {
        CutKey k;
        k.kind = "bars";
        k.seconds = seconds;
        k.amount = amount;
        return put(at, k);
    }

    CutKey@ mark(float at, const string &in name)
    {
        CutKey k;
        k.kind = "mark";
        k.name = name;
        return put(at, k);
    }

    // Takes a key out.
    void remove(CutKey@ k)
    {
        int at = keys.findByRef(k);
        if (at >= 0)
            keys.removeAt(at);
    }

    // After a key's time has been changed, so they are in order again.
    void order()
    {
        for (uint i = 1; i < keys.length(); i++)
        {
            CutKey@ k = keys[i];
            int j = int(i) - 1;
            while (j >= 0 && keys[j].at > k.at)
            {
                @keys[j + 1] = keys[j];
                j--;
            }
            @keys[j + 1] = k;
        }
    }

    // How long it is: to its last key, and what that key lasts.
    float get_length() const property
    {
        float end = 0;
        for (uint i = 0; i < keys.length(); i++)
            end = max(end, keys[i].at + (keys[i].kind == "animate" ? 0.0f : keys[i].seconds));
        return end;
    }

    void play(float from = 0)
    {
        seek(from);
        playing = true;
        ended = false;
    }

    void stop() { playing = false; }

    // To the end, as a player skips it: everything as it is then.
    void skip()
    {
        seek(length);
        playing = false;
        ended = true;
    }

    // Goes to a moment: the camera and actors where they are then, each actor playing what it played, that far in.
    // Sounds and marks before it aren't played.
    void seek(float t)
    {
        time = max(0.0f, min(t, length));
        heardNow.resize(0);
        for (uint a = 0; a < actorNames.length(); a++)
        {
            CutKey@ last = null;
            for (uint i = 0; i < keys.length() && keys[i].at <= time; i++)
                if (keys[i].kind == "animate" && keys[i].actor == actorNames[a])
                    @last = keys[i];
            Entity@ e = actorEntities[a];
            if (last !is null && e !is null)
            {
                e.animate(last.name, last.loop, 0);
                e.animationTime = time - last.at;
            }
        }
        pose();
    }

    void update(float dt)
    {
        heardNow.resize(0);
        if (!playing)
        {
            pose();
            return;
        }
        float was = time;
        float end = length;
        time = min(time + dt * speed, end);
        // What starts between then and now.
        for (uint i = 0; i < keys.length(); i++)
        {
            CutKey@ k = keys[i];
            if (k.at <= was || k.at > time)
                if (!(was == 0 && k.at == 0))
                    continue;
            if (k.kind == "animate")
            {
                Entity@ e = actorEntity(k.actor);
                if (e !is null)
                {
                    e.animate(k.name, k.loop, k.seconds);
                    // Asked again for what it plays, it would go on; from the start, as the key says.
                    if (e.animationTime > time - k.at + 0.05f)
                        e.animationTime = time - k.at;
                }
            }
            else if (k.kind == "sound")
                Assets::sound(k.name).play(k.amount);
            else if (k.kind == "mark")
            {
                heardNow.insertLast(k.name);
                if (heard !is null)
                    heard(k.name);
            }
        }
        pose();
        if (time >= end)
        {
            playing = false;
            ended = true;
        }
    }

    bool happened(const string &in mark) const { return heardNow.find(mark) >= 0; }

    // The camera where it is now, as update leaves it: for a game that sets it again in draw.
    void aim()
    {
        Vec3 from, to;
        float angle;
        if (cameraAt(time, from, to, angle))
            Space::camera(from, to, angle);
    }

    // The words, bars and fade, over the picture: after Space::draw.
    void draw(Canvas@ c, Font@ font)
    {
        float w = c.width, h = c.height;
        float bar = level("bars", 0) * h * 0.11f;
        if (bar > 0.5f)
        {
            c.rect(0, 0, w, bar, Color(0, 0, 0, 1));
            c.rect(0, h - bar, w, bar, Color(0, 0, 0, 1));
        }
        for (uint i = 0; i < keys.length(); i++)
        {
            CutKey@ k = keys[i];
            if (k.kind != "say" || time < k.at || time > k.at + k.seconds)
                continue;
            float shown = min(1.0f, min(time - k.at, k.at + k.seconds - time) * 5);
            string line = k.who.isEmpty() ? k.name : k.who + ": " + k.name;
            Vec2 size = font.measure(line);
            float y = h - max(bar, h * 0.06f) - size.y - 14;
            c.roundRect(w / 2 - size.x / 2 - 16, y - 8, size.x + 32, size.y + 16, 10, Color(0, 0, 0, 0.55f * shown));
            c.text(font, line, w / 2 - size.x / 2, y, Color(1, 1, 1, shown));
        }
        Color f = fadeAt(time);
        if (f.a > 0.002f)
            c.rect(0, 0, w, h, f);
    }

    // --- Where things are at a time ---

    private void pose()
    {
        Vec3 from, to;
        float angle;
        if (cameraAt(time, from, to, angle))
            Space::camera(from, to, angle);
        for (uint a = 0; a < actorNames.length(); a++)
        {
            Entity@ e = actorEntities[a];
            Vec3 place;
            float facing;
            if (e !is null && moveAt(actorNames[a], time, place, facing))
            {
                e.place = place;
                e.angles = Vec3(0, facing, 0);
            }
        }
    }

    // The keys of a kind (and actor), in order.
    private array<CutKey@>@ track(const string &in kind, const string &in actor = "")
    {
        array<CutKey@> found;
        for (uint i = 0; i < keys.length(); i++)
            if (keys[i].kind == kind && keys[i].actor == actor)
                found.insertLast(keys[i]);
        return found;
    }

    // Which two keys a time is between, and how far, as the second is come to.
    private bool between(array<CutKey@>@ t, float at, int &out a, int &out b, float &out part)
    {
        if (t.length() == 0)
            return false;
        b = 0;
        while (b < int(t.length()) && t[b].at <= at)
            b++;
        if (b == 0 || b == int(t.length()))
        {
            a = b = b == 0 ? 0 : int(t.length()) - 1;
            part = 0;
            return true;
        }
        a = b - 1;
        float span = t[b].at - t[a].at;
        part = span > 0 ? (at - t[a].at) / span : 1;
        string ease = t[b].ease;
        if (ease == "cut")
            part = 0;
        else if (ease == "ease")
            part = part * part * (3 - 2 * part);
        return true;
    }

    // Through the keys before and after as well, unless it eases or goes in a line.
    private Vec3 curve(array<CutKey@>@ t, int a, int b, float part, bool second)
    {
        Vec3 p1 = second ? t[a].to : t[a].from;
        Vec3 p2 = second ? t[b].to : t[b].from;
        if (a == b || t[b].ease != "smooth")
            return p1 + (p2 - p1) * part;
        Vec3 p0 = a > 0 && t[a].ease != "cut" ? (second ? t[a - 1].to : t[a - 1].from) : p1 * 2 - p2;
        Vec3 p3 = b + 1 < int(t.length()) && t[b + 1].ease == "smooth" ? (second ? t[b + 1].to : t[b + 1].from) : p2 * 2 - p1;
        float u = part, u2 = u * u, u3 = u2 * u;
        return (p1 * 2 + (p2 - p0) * u + (p0 * 2 - p1 * 5 + p2 * 4 - p3) * u2 + (p1 * 3 - p0 - p2 * 3 + p3) * u3) * 0.5f;
    }

    bool cameraAt(float at, Vec3 &out from, Vec3 &out to, float &out angle)
    {
        array<CutKey@>@ t = track("camera");
        int a, b;
        float part;
        if (!between(t, at, a, b, part))
            return false;
        from = curve(t, a, b, part, false);
        to = curve(t, a, b, part, true);
        angle = t[a].angle + (t[b].angle - t[a].angle) * part;
        return true;
    }

    bool moveAt(const string &in actor, float at, Vec3 &out place, float &out facing)
    {
        array<CutKey@>@ t = track("move", actor);
        int a, b;
        float part;
        if (!between(t, at, a, b, part))
            return false;
        place = curve(t, a, b, part, false);
        // The short way round.
        float turn = t[b].angle - t[a].angle;
        while (turn > 180)
            turn -= 360;
        while (turn < -180)
            turn += 360;
        facing = t[a].angle + turn * part;
        return true;
    }

    // A fade or the bars: from what it was to each key's, over its seconds.
    float level(const string &in kind, float otherwise)
    {
        float now = otherwise;
        for (uint i = 0; i < keys.length() && keys[i].at <= time; i++)
        {
            CutKey@ k = keys[i];
            if (k.kind != kind)
                continue;
            float part = k.seconds > 0 ? min(1.0f, (time - k.at) / k.seconds) : 1;
            now = now + (k.amount - now) * part;
        }
        return now;
    }

    Color fadeAt(float at)
    {
        Color now = Color(0, 0, 0, 0);
        for (uint i = 0; i < keys.length() && keys[i].at <= at; i++)
        {
            CutKey@ k = keys[i];
            if (k.kind != "fade")
                continue;
            float part = k.seconds > 0 ? min(1.0f, (at - k.at) / k.seconds) : 1;
            // Toward its colour; from nothing, only the alpha changes.
            Color was = now.a < 0.002f ? Color(k.color.r, k.color.g, k.color.b, 0) : now;
            Color to = k.color.a < 0.002f ? Color(was.r, was.g, was.b, 0) : k.color;
            now = Color(was.r + (to.r - was.r) * part, was.g + (to.g - was.g) * part, was.b + (to.b - was.b) * part, was.a + (to.a - was.a) * part);
        }
        return now;
    }

    // --- Kept as JSON ---

    private CutKey@ put(float at, CutKey@ k)
    {
        k.at = max(0.0f, at);
        uint i = keys.length();
        while (i > 0 && keys[i - 1].at > k.at)
            i--;
        keys.insertAt(i, k);
        return k;
    }

    string text() const
    {
        Json@ j = Json();
        Json@ all = Json();
        for (uint i = 0; i < keys.length(); i++)
        {
            const CutKey@ k = keys[i];
            Json@ one = Json();
            one.set("at", k.at);
            one.set("kind", k.kind);
            if (k.kind == "camera" || k.kind == "move")
            {
                if (k.kind == "move")
                    one.set("actor", k.actor);
                one.set(k.kind == "camera" ? "from" : "place", vec(k.from));
                if (k.kind == "camera")
                    one.set("to", vec(k.to));
                one.set(k.kind == "camera" ? "angle" : "facing", k.angle);
                if (k.ease != "smooth")
                    one.set("ease", k.ease);
            }
            else if (k.kind == "animate")
            {
                one.set("actor", k.actor);
                one.set("animation", k.name);
                if (!k.loop)
                    one.set("loop", false);
                one.set("change", k.seconds);
            }
            else if (k.kind == "say")
            {
                one.set("seconds", k.seconds);
                one.set("who", k.who);
                one.set("words", k.name);
            }
            else if (k.kind == "sound")
            {
                one.set("sound", k.name);
                one.set("volume", k.amount);
            }
            else if (k.kind == "fade")
            {
                one.set("seconds", k.seconds);
                Json@ c = Json();
                c.add(k.color.r);
                c.add(k.color.g);
                c.add(k.color.b);
                c.add(k.color.a);
                one.set("color", c);
            }
            else if (k.kind == "bars")
            {
                one.set("seconds", k.seconds);
                one.set("amount", k.amount);
            }
            else if (k.kind == "mark")
                one.set("mark", k.name);
            all.add(one);
        }
        j.set("keys", all);
        return j.write();
    }

    private Json@ vec(const Vec3 &in v) const
    {
        Json@ p = Json();
        p.add(v.x);
        p.add(v.y);
        p.add(v.z);
        return p;
    }

    private Vec3 vec3(Json@ p) const { return Vec3(float(p[0].number()), float(p[1].number()), float(p[2].number())); }

    // Keys from JSON, as text() makes, in place of those there were. False, and nothing changed, if it isn't a cutscene.
    bool read(const string &in text)
    {
        Json@ j = Json();
        string error;
        if (!j.parse(text, error) || !j["keys"].isArray)
            return false;
        keys.resize(0);
        Json@ all = j["keys"];
        for (uint i = 0; i < all.count; i++)
        {
            Json@ one = all[i];
            float at = float(one["at"].number());
            string kind = one["kind"].text();
            string ease = one["ease"].text("smooth");
            if (kind == "camera")
                camera(at, vec3(one["from"]), vec3(one["to"]), float(one["angle"].number(60)), ease);
            else if (kind == "move")
                move(at, one["actor"].text(), vec3(one["place"]), float(one["facing"].number()), ease);
            else if (kind == "animate")
                animate(at, one["actor"].text(), one["animation"].text(), one["loop"].flag(true), float(one["change"].number(0.25f)));
            else if (kind == "say")
                say(at, float(one["seconds"].number(2)), one["who"].text(), one["words"].text());
            else if (kind == "sound")
                sound(at, one["sound"].text(), float(one["volume"].number(1)));
            else if (kind == "fade")
                fade(at, float(one["seconds"].number()), Color(float(one["color"][0].number()), float(one["color"][1].number()), float(one["color"][2].number()), float(one["color"][3].number())));
            else if (kind == "bars")
                bars(at, float(one["seconds"].number()), float(one["amount"].number(1)));
            else if (kind == "mark")
                mark(at, one["mark"].text());
        }
        time = 0;
        playing = false;
        ended = false;
        return true;
    }

    bool load(const string &in name) { return read(Assets::read(name)); }
}
