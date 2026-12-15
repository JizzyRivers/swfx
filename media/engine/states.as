// Animation states, as a graph: #include "engine:states.as"
//
// Each state plays one of a model's animations, looping or not, or a blend of several by values the game sets; one that
// doesn't loop may say what comes after it finishes. Links between states say how long the change takes, and whether to
// wait for the first to finish. travel(state) goes there the shortest way along links, playing each state between in
// turn: asked for "jump" while running, it can go run -> leap -> jump without the game asking for the leap. jump(state)
// goes straight there.
//
//     AnimationStates moves(robot);
//     moves.add("idle");
//     moves.add("walk");
//     moves.add("wave", "wave", false, "idle");          // waves once, then idles
//     moves.link("idle", "walk", 0.2f, true);            // and back
//     moves.link("idle", "wave");
//     moves.start("idle");
//     ...each update: moves.update(dt);  and  moves.travel(speed > 0.1f ? "walk" : "idle");
//
// Or the graph can go by itself, from values the game sets: links that go when their conditions hold, from a state or
// from any ("*"), blends that follow values, and marks at points of a state's animation that say when they are passed:
//
//     moves.addBlend("move", array<string> = { "idle", "walk", "run" }, array<float> = { 0, 1.5f, 4 }, "speed");
//     moves.add("jump", "jump", false, "move");
//     moves.link("move", "jump", 0.1f).when("jump");           // a trigger: set, then used up by the change
//     moves.link("*", "fall", 0.2f).whenNot("grounded");       // from wherever it is
//     moves.link("fall", "move", 0.15f).when("grounded");
//     moves.mark("move", 0, "step");  moves.mark("move", 0.5f, "step");
//     @moves.heard = AnimationHeard(this.onStep);
//     ...each update: moves.set("speed", speed);  moves.set("grounded", onGround);  if (jumped) moves.trigger("jump");
//                     moves.update(dt);  and  if (moves.happened("step")) footstep();

class AnimationState
{
    string name;
    string animation;
    bool loop = true;
    string next;       // after it finishes, if it doesn't loop
    // A blend: its animations, at points along a line or on a plane, by the values named.
    array<string> blend;
    array<float> at;
    array<Vec2> atPlane;
    string by;
    string byY;        // on a plane, the value up it
    array<float> marks;      // points of its animation, 0 to 1
    array<string> markNames;
    Vec2 place;              // where an editor draws it; nothing else minds
}

class AnimationCondition
{
    string value;
    string test;       // >, <, >=, <=, ==, !=
    float than;
}

class AnimationLink
{
    string from;       // "*" for any state
    string to;
    float change = 0.25f;    // seconds
    bool atEnd = false;      // only once the first has finished
    array<AnimationCondition@> conditions;   // all must hold for it to go by itself; none, it goes only when asked

    // Goes by itself when a value compares so: when("speed", ">", 0.1f).
    AnimationLink@ when(const string &in value, const string &in test, float than)
    {
        AnimationCondition c;
        c.value = value;
        c.test = test;
        c.than = than;
        conditions.insertLast(c);
        return this;
    }

    // When a value is true, or a trigger has been set.
    AnimationLink@ when(const string &in value) { return when(value, "!=", 0); }
    AnimationLink@ whenNot(const string &in value) { return when(value, "==", 0); }
}

funcdef void AnimationEntered(const string &in state);
funcdef void AnimationHeard(const string &in state, const string &in mark);

class AnimationStates
{
    Entity@ entity;
    array<AnimationState@> states;
    array<AnimationLink@> links;
    string state;              // where it is
    array<string> route;       // where it is going, after this
    AnimationEntered@ entered; // told of each state it comes to
    AnimationHeard@ heard;     // told of each mark passed
    array<string> heardNow;    // the marks passed in the last update
    private array<string> names;     // values the game sets
    private array<float> values;
    private array<bool> triggers;    // used up by the change they make
    string first;              // the state started in, as start() or the file says
    private float change = 0.25f;
    private bool started = false;   // its animation has begun: asking again for one that has finished would start it again
    private float phase = 0;        // how far through its animation it was at the last update

    AnimationStates(Entity@ entity)
    {
        @this.entity = entity;
    }

    // A state; its animation is of the same name unless told.
    void add(const string &in name, const string &in animation = "", bool loop = true, const string &in next = "")
    {
        AnimationState s;
        s.name = name;
        s.animation = animation.isEmpty() ? name : animation;
        s.loop = loop;
        s.next = next;
        states.insertLast(s);
    }

    // A state that blends animations at points along a line by a value: idle at 0, walk at 1.5 and run at 4, by "speed".
    void addBlend(const string &in name, array<string>@ animations, array<float>@ at, const string &in by)
    {
        AnimationState s;
        s.name = name;
        s.blend = animations;
        s.at = at;
        s.by = by;
        states.insertLast(s);
    }

    // One that blends them at points on a plane, by two values: across by "side", up by "ahead".
    void addBlend(const string &in name, array<string>@ animations, array<Vec2>@ at, const string &in by, const string &in byY)
    {
        AnimationState s;
        s.name = name;
        s.blend = animations;
        s.atPlane = at;
        s.by = by;
        s.byY = byY;
        states.insertLast(s);
    }

    // A point of a state's animation, 0 to 1 through it (through its steps, for a blend), that is heard when passed.
    void mark(const string &in state, float at, const string &in name)
    {
        AnimationState@ s = find(state);
        if (s is null)
            return;
        s.marks.insertLast(at);
        s.markNames.insertLast(name);
    }

    // A way from one state ("*": any) to another, and back too if both. Given conditions, it goes by itself.
    AnimationLink@ link(const string &in from, const string &in to, float change = 0.25f, bool both = false, bool atEnd = false)
    {
        AnimationLink l;
        l.from = from;
        l.to = to;
        l.change = change;
        l.atEnd = atEnd;
        links.insertLast(l);
        if (both)
            link(to, from, change, false, atEnd);
        return l;
    }

    // The values links and blends go by: numbers, true or false, and triggers, true until a change uses them.
    void set(const string &in name, float value) { slot(name, false); values[names.find(name)] = value; }
    void set(const string &in name, bool value) { set(name, value ? 1.0f : 0.0f); }
    void trigger(const string &in name) { slot(name, true); values[names.find(name)] = 1; }
    float get(const string &in name) const
    {
        int i = names.find(name);
        return i < 0 ? 0 : values[i];
    }

    // Whether a mark of that name was passed in the last update.
    bool happened(const string &in mark) const { return heardNow.find(mark) >= 0; }

    AnimationState@ find(const string &in name)
    {
        for (uint i = 0; i < states.length(); i++)
            if (states[i].name == name)
                return states[i];
        return null;
    }

    AnimationLink@ linkOf(const string &in from, const string &in to)
    {
        for (uint i = 0; i < links.length(); i++)
            if (links[i].from == from && links[i].to == to)
                return links[i];
        return null;
    }

    // Straight there, changing over so many seconds.
    void jump(const string &in name, float seconds = 0.25f)
    {
        if (find(name) is null)
            return;
        route.resize(0);
        enter(name, seconds);
    }

    void start(const string &in name)
    {
        first = name;
        jump(name, 0);
    }

    // Where a file read says to start, or the first state.
    void start() { start(first.isEmpty() && states.length() > 0 ? states[0].name : first); }

    // There by the shortest way along links. False if there is none; asking again for where it is going does nothing.
    bool travel(const string &in name)
    {
        if (state.isEmpty())
        {
            jump(name, 0);
            return find(name) !is null;
        }
        if ((route.length() > 0 && route[route.length() - 1] == name) || (route.length() == 0 && state == name))
            return true;
        // Breadth first: each state reached is reached the shortest way.
        array<string> seen = { state };
        array<int> from = { -1 };
        for (uint at = 0; at < seen.length(); at++)
        {
            for (uint i = 0; i < links.length(); i++)
            {
                if (links[i].from != seen[at] || seen.find(links[i].to) >= 0)
                    continue;
                seen.insertLast(links[i].to);
                from.insertLast(int(at));
                if (links[i].to == name)
                {
                    route.resize(0);
                    for (int k = int(seen.length()) - 1; k > 0; k = from[k])
                        route.insertAt(0, seen[k]);
                    return true;
                }
            }
        }
        return false;
    }

    // Whether it has stopped: in a state that doesn't loop, finished, with nowhere to go.
    bool get_finished() const property
    {
        return route.length() == 0 && started && entity.animated;
    }

    void update(float dt)
    {
        heardNow.resize(0);
        if (state.isEmpty())
            return;
        AnimationState@ now = find(state);
        // Until the model has arrived, it is asked again.
        if (!started)
            started = play(now, change);
        if (now.blend.length() > 0)
        {
            if (now.atPlane.length() > 0)
                entity.blendAt = Vec2(get(now.by), get(now.byY));
            else
                entity.blendBy = get(now.by);
        }
        bool done = started && now.blend.length() == 0 && !now.loop && entity.animated;
        listen(now);
        if (route.length() > 0)
        {
            AnimationLink@ l = linkOf(state, route[0]);
            if (l is null || !l.atEnd || done)
            {
                string to = route[0];
                route.removeAt(0);
                enter(to, l is null ? 0.25f : l.change);
            }
            return;
        }
        // Links that go by themselves: the first whose conditions hold, from here or from any state.
        for (uint i = 0; i < links.length(); i++)
        {
            AnimationLink@ l = links[i];
            if (l.conditions.length() == 0 || (l.from != state && l.from != "*") || l.to == state || (l.atEnd && !done) || !holds(l))
                continue;
            for (uint k = 0; k < l.conditions.length(); k++)
            {
                int v = names.find(l.conditions[k].value);
                if (v >= 0 && triggers[v])
                    values[v] = 0;
            }
            enter(l.to, l.change);
            return;
        }
        if (done && !now.next.isEmpty())
        {
            AnimationLink@ l = linkOf(state, now.next);
            enter(now.next, l is null ? 0.25f : l.change);
        }
    }

    private void slot(const string &in name, bool trigger)
    {
        int i = names.find(name);
        if (i < 0)
        {
            names.insertLast(name);
            values.insertLast(0);
            triggers.insertLast(trigger);
        }
        else if (trigger)
            triggers[i] = true;
    }

    private bool holds(AnimationLink@ l)
    {
        for (uint k = 0; k < l.conditions.length(); k++)
        {
            AnimationCondition@ c = l.conditions[k];
            float v = get(c.value);
            bool ok = c.test == ">" ? v > c.than : c.test == "<" ? v < c.than : c.test == ">=" ? v >= c.than : c.test == "<=" ? v <= c.than
                : c.test == "==" ? v == c.than : v != c.than;
            if (!ok)
                return false;
        }
        return true;
    }

    // The marks passed since the last update: round the end and on from the start, where it loops.
    private void listen(AnimationState@ now)
    {
        if (!started)
            return;
        float was = phase;
        phase = entity.animationPhase;
        if (now.marks.length() == 0 || phase == was)
            return;
        bool round = phase < was;
        for (uint i = 0; i < now.marks.length(); i++)
        {
            float m = now.marks[i];
            bool passed = round ? (m > was || m <= phase) : (m > was && m <= phase);
            if (!passed)
                continue;
            heardNow.insertLast(now.markNames[i]);
            if (heard !is null)
                heard(now.name, now.markNames[i]);
        }
    }

    private bool play(AnimationState@ s, float seconds)
    {
        if (s.blend.length() == 0)
            return entity.animate(s.animation, s.loop, seconds);
        if (s.atPlane.length() > 0)
            return entity.animateBlend(s.blend, s.atPlane, seconds);
        return entity.animateBlend(s.blend, s.at, seconds);
    }

    private void enter(const string &in name, float seconds)
    {
        AnimationState@ s = find(name);
        if (s is null)
            return;
        state = name;
        change = seconds;
        started = play(s, seconds);
        // Marks at its very start are heard as it begins.
        phase = -0.0001f;
        if (entered !is null)
            entered(name);
    }

    // The graph as JSON, to keep and read again: Assets::write("asset:robot-moves.json", moves.text()). What it is
    // doing now isn't kept, nor the values the game sets.
    string text() const
    {
        Json@ j = Json();
        if (!first.isEmpty())
            j.set("start", first);
        Json@ all = Json();
        for (uint i = 0; i < states.length(); i++)
        {
            const AnimationState@ st = states[i];
            Json@ one = Json();
            one.set("name", st.name);
            if (st.blend.length() > 0)
            {
                Json@ names = Json();
                Json@ at = Json();
                for (uint k = 0; k < st.blend.length(); k++)
                {
                    names.add(st.blend[k]);
                    if (st.atPlane.length() > k)
                    {
                        Json@ p = Json();
                        p.add(st.atPlane[k].x);
                        p.add(st.atPlane[k].y);
                        at.add(p);
                    }
                    else if (st.at.length() > k)
                        at.add(st.at[k]);
                }
                one.set("blend", names);
                one.set("at", at);
                one.set("by", st.by);
                if (st.atPlane.length() > 0)
                    one.set("byY", st.byY);
            }
            else
            {
                if (st.animation != st.name)
                    one.set("animation", st.animation);
                if (!st.loop)
                    one.set("loop", false);
                if (!st.next.isEmpty())
                    one.set("next", st.next);
            }
            if (st.marks.length() > 0)
            {
                Json@ marks = Json();
                for (uint k = 0; k < st.marks.length(); k++)
                {
                    Json@ m = Json();
                    m.add(st.marks[k]);
                    m.add(st.markNames[k]);
                    marks.add(m);
                }
                one.set("marks", marks);
            }
            Json@ place = Json();
            place.add(st.place.x);
            place.add(st.place.y);
            one.set("place", place);
            all.add(one);
        }
        j.set("states", all);
        Json@ ways = Json();
        for (uint i = 0; i < links.length(); i++)
        {
            const AnimationLink@ l = links[i];
            Json@ one = Json();
            one.set("from", l.from);
            one.set("to", l.to);
            one.set("change", l.change);
            if (l.atEnd)
                one.set("atEnd", true);
            if (l.conditions.length() > 0)
            {
                Json@ when = Json();
                for (uint k = 0; k < l.conditions.length(); k++)
                {
                    Json@ c = Json();
                    c.add(l.conditions[k].value);
                    c.add(l.conditions[k].test);
                    c.add(l.conditions[k].than);
                    when.add(c);
                }
                one.set("when", when);
            }
            ways.add(one);
        }
        j.set("links", ways);
        return j.write();
    }

    // A graph from JSON, as text() makes, in place of the states and links there were. False, and nothing changed,
    // if it isn't one. Then start() goes to where it says.
    bool read(const string &in text)
    {
        Json@ j = Json();
        string error;
        if (!j.parse(text, error) || !j["states"].isArray)
            return false;
        states.resize(0);
        links.resize(0);
        route.resize(0);
        state = "";
        first = j["start"].text();
        Json@ all = j["states"];
        for (uint i = 0; i < all.count; i++)
        {
            Json@ one = all[i];
            string name = one["name"].text();
            if (name.isEmpty())
                continue;
            if (one["blend"].isArray)
            {
                array<string> names;
                for (uint k = 0; k < one["blend"].count; k++)
                    names.insertLast(one["blend"][k].text());
                if (one.has("byY"))
                {
                    array<Vec2> at;
                    for (uint k = 0; k < one["at"].count; k++)
                        at.insertLast(Vec2(float(one["at"][k][0].number()), float(one["at"][k][1].number())));
                    addBlend(name, names, at, one["by"].text(), one["byY"].text());
                }
                else
                {
                    array<float> at;
                    for (uint k = 0; k < one["at"].count; k++)
                        at.insertLast(float(one["at"][k].number()));
                    addBlend(name, names, at, one["by"].text());
                }
            }
            else
                add(name, one["animation"].text(name), one["loop"].flag(true), one["next"].text());
            for (uint k = 0; k < one["marks"].count; k++)
                mark(name, float(one["marks"][k][0].number()), one["marks"][k][1].text());
            states[states.length() - 1].place = Vec2(float(one["place"][0].number()), float(one["place"][1].number()));
        }
        Json@ ways = j["links"];
        for (uint i = 0; i < ways.count; i++)
        {
            Json@ one = ways[i];
            AnimationLink@ l = link(one["from"].text(), one["to"].text(), float(one["change"].number(0.25f)), false, one["atEnd"].flag());
            for (uint k = 0; k < one["when"].count; k++)
                l.when(one["when"][k][0].text(), one["when"][k][1].text(), float(one["when"][k][2].number()));
        }
        return true;
    }

    // The same from a file: moves.load("asset:robot-moves.json"), then moves.start().
    bool load(const string &in name) { return read(Assets::read(name)); }
}
