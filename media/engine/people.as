// A crowd of hundreds: #include "engine:people.as"
//
// People walk about an area, each to somewhere and then stands a while, keeping out of each other's way, and run from
// what you tell them to. However many there are, only a few models are posed each frame: a handful walking, each at
// another point of its stride, a few running and a few standing, and everyone is a copy of one of them, in its own
// place, facing its own way, tinted its own colour. So a crowd costs little more than its copies.
//
//     People town(Assets::model("shared:model/robot.glb"), Vec3(-30, 0, -30), Vec3(30, 0, 30));
//     town.farModel(Assets::model("shared:model/robot-far.glb"));    // plainer, for those away from the camera
//     for (uint i = 0; i < 300; i++)
//         town.add(Vec3(random(-30, 30), 0, random(-30, 30)), hsv(random(0, 1), 0.4f, 0.9f));
//     ...each update: town.update(dt);          // town.fear(place, 6) as something comes through
//
// The models should have animations to walk, to run and to stand (named as you say), facing +z, and the far one the
// same bones and animations as the near.

class People
{
    Vec3 low, high;              // the area they walk about in
    float walkSpeed = 1.4f;      // metres a second, at which the walk looks right
    float runSpeed = 4.5f;
    float spacing = 0.8f;        // how near they come to each other
    float waitLeast = 1, waitMost = 6;   // seconds standing, once somewhere
    private float farFrom = 14;

    private Model@ nearModel, plain;
    private uint poses;
    private string walkName, runName, standName;
    // Posed models: walking, running and standing, near and far.
    private array<array<Entity@>> groups = array<array<Entity@>>(6);
    private array<Vec3> places, goals, moving, apart;
    private array<float> headings, waits, sizes, paces, scared;
    private array<Color> tints;
    private array<int> groupOf, copyOf;
    private Vec3 fearAt;
    private float fearRadius = 0;
    private uint frame = 0;
    private array<int> cellFirst, nextInCell;

    People(Model@ model, const Vec3 &in low, const Vec3 &in high, uint poses = 6, const string &in walk = "walk", const string &in run = "run", const string &in stand = "idle")
    {
        this.low = low;
        this.high = high;
        this.poses = poses < 1 ? 1 : poses > 16 ? 16 : poses;
        walkName = walk;
        runName = run;
        standName = stand;
        @nearModel = model;
        posed(model, 0);
    }

    // A plainer model drawn for those further than so many metres from the camera: the same bones and animations.
    void farModel(Model@ model, float from = 14)
    {
        farFrom = from;
        @plain = model;
        if (model !is null && groups[3].length() == 0)
            posed(model, 3);
    }

    // One model for each point of an animation, spread through it so that no two move together.
    private void posed(Model@ model, uint first)
    {
        uint half = poses >= 2 ? poses / 2 : 1;
        for (uint g = 0; g < 3; g++)
        {
            string name = g == 0 ? walkName : g == 1 ? runName : standName;
            uint count = g == 0 ? poses : half;
            for (uint i = 0; i < count; i++)
            {
                Entity@ e = Space::spawn(Vec3());
                e.model(model);
                e.animate(name, true, 0);
                e.animationTime = model.animationLength(name) * float(i) / float(count);
                e.visible = false;
                groups[first + g].insertLast(e);
            }
        }
    }

    uint get_count() const { return places.length(); }
    Vec3 place(uint i) const { return places[i]; }

    // Someone, standing somewhere: tinted, and so big (1 as the model is).
    uint add(const Vec3 &in at, const Color &in tint = White, float size = 1)
    {
        places.insertLast(Vec3(at.x, Space::height(at.x, at.z), at.z));
        goals.insertLast(at);
        moving.insertLast(Vec3());
        apart.insertLast(Vec3());
        headings.insertLast(random(0, 6.283f));
        waits.insertLast(random(0, waitMost));
        sizes.insertLast(size);
        paces.insertLast(random(0.85f, 1.15f));
        scared.insertLast(0);
        tints.insertLast(tint);
        groupOf.insertLast(-1);
        copyOf.insertLast(-1);
        return places.length() - 1;
    }

    // Sends one somewhere.
    void goTo(uint i, const Vec3 &in place)
    {
        goals[i] = place;
        waits[i] = 0;
    }

    // Those within so far of a place run from it, for this update.
    void fear(const Vec3 &in at, float radius)
    {
        fearAt = at;
        fearRadius = radius;
    }

    void update(float dt)
    {
        uint n = places.length();
        frame++;
        // Who is near whom, for half of them each update (the other half keep how they were kept apart): a grid of
        // cells as big as they keep apart.
        float cell = spacing * 2;
        int across = int(max(0.0f, high.x - low.x) / cell) + 1, down = int(max(0.0f, high.z - low.z) / cell) + 1;
        cellFirst.resize(across * down);
        for (uint c = 0; c < cellFirst.length(); c++)
            cellFirst[c] = -1;
        nextInCell.resize(n);
        for (uint i = 0; i < n; i++)
        {
            int c = cellOf(places[i], cell, across, down);
            nextInCell[i] = cellFirst[c];
            cellFirst[c] = int(i);
        }
        float near = spacing * spacing;
        for (uint i = frame % 2; i < n; i += 2)
        {
            Vec3 at = places[i];
            Vec3 push;
            int cx = int((at.x - low.x) / cell), cz = int((at.z - low.z) / cell);
            for (int z = cz - 1; z <= cz + 1; z++)
            {
                if (z < 0 || z >= down)
                    continue;
                for (int x = cx - 1; x <= cx + 1; x++)
                {
                    if (x < 0 || x >= across)
                        continue;
                    for (int k = cellFirst[z * across + x]; k >= 0; k = nextInCell[k])
                    {
                        Vec3 d = at - places[k];
                        d.y = 0;
                        float dd = d.lengthSquared();
                        if (dd < near && dd > 1e-6f)
                        {
                            float distance = d.length();
                            push += d * ((spacing - distance) / distance);
                        }
                    }
                }
            }
            apart[i] = push;
        }

        float blend = min(1.0f, dt * 4), turnMost = dt * 6;
        for (uint i = 0; i < n; i++)
        {
            Vec3 at = places[i];
            Vec3 want;
            // Afraid: away, running, for a while after.
            if (fearRadius > 0)
            {
                Vec3 from = at - fearAt;
                from.y = 0;
                if (from.lengthSquared() < fearRadius * fearRadius)
                {
                    scared[i] = 1.5f;
                    goals[i] = at + (from.lengthSquared() > 1e-4f ? from.normalized() : Vec3(1, 0, 0)) * 4;
                }
            }
            if (scared[i] > 0)
            {
                scared[i] -= dt;
                Vec3 to = goals[i] - at;
                to.y = 0;
                want = to.lengthSquared() > 1e-4f ? to.normalized() * (runSpeed * paces[i]) : Vec3();
                waits[i] = 0;
            }
            else if (waits[i] > 0)
                waits[i] -= dt;
            else
            {
                Vec3 to = goals[i] - at;
                to.y = 0;
                if (to.lengthSquared() < 0.25f)
                {
                    waits[i] = random(waitLeast, waitMost);
                    goals[i] = Vec3(random(low.x, high.x), 0, random(low.z, high.z));
                }
                else
                    want = to.normalized() * (walkSpeed * paces[i]);
            }
            Vec3 v = moving[i] + (want + apart[i] * 3 - moving[i]) * blend;
            moving[i] = v;
            at += v * dt;
            at.x = at.x < low.x ? low.x : at.x > high.x ? high.x : at.x;
            at.z = at.z < low.z ? low.z : at.z > high.z ? high.z : at.z;
            at.y = Space::height(at.x, at.z);
            places[i] = at;
            // Turned toward where it goes, never too quickly.
            if (v.lengthSquared() > 0.04f)
            {
                float turn = atan2(v.x, v.z) - headings[i];
                if (turn > 3.1416f) turn -= 6.2832f;
                else if (turn < -3.1416f) turn += 6.2832f;
                headings[i] += turn > turnMost ? turnMost : turn < -turnMost ? -turnMost : turn;
            }
        }
        fearRadius = 0;
        draw();
    }

    private int cellOf(const Vec3 &in p, float cell, int across, int down)
    {
        int x = int((p.x - low.x) / cell), z = int((p.z - low.z) / cell);
        x = x < 0 ? 0 : x >= across ? across - 1 : x;
        z = z < 0 ? 0 : z >= down ? down - 1 : z;
        return z * across + x;
    }

    // Each one a copy of a posed model: walking, running or standing as it goes, near or far. While nobody changes
    // which, the copies are only moved; when someone does, they are all made again.
    private void draw()
    {
        uint n = places.length();
        Vec3 eye = Space::eye;
        float far2 = plain !is null ? farFrom * farFrom : 1e30f;
        float runFrom = (walkSpeed + runSpeed) * 0.5f, walkFrom = walkSpeed * 0.3f;
        bool changed = false;
        for (uint i = 0; i < n; i++)
        {
            float speed2 = moving[i].lengthSquared();
            int g = speed2 > runFrom * runFrom ? 1 : speed2 > walkFrom * walkFrom ? 0 : 2;
            if ((places[i] - eye).lengthSquared() > far2)
                g += 3;
            if (g != groupOf[i])
            {
                changed = true;
                groupOf[i] = g;
            }
        }
        if (changed)
        {
            for (uint g = 0; g < 6; g++)
                for (uint k = 0; k < groups[g].length(); k++)
                    groups[g][k].clearCopies();
            for (uint i = 0; i < n; i++)
            {
                array<Entity@>@ group = groups[groupOf[i]];
                copyOf[i] = group[i % group.length()].addCopy(places[i], Quat(Vec3(0, 1, 0), headings[i] * 57.2958f), Vec3(1, 1, 1) * sizes[i], tints[i]);
            }
            for (uint g = 0; g < 6; g++)
                for (uint k = 0; k < groups[g].length(); k++)
                    groups[g][k].visible = groups[g][k].copies > 0;
            return;
        }
        for (uint i = 0; i < n; i++)
        {
            array<Entity@>@ group = groups[groupOf[i]];
            group[i % group.length()].setCopy(uint(copyOf[i]), places[i], Quat(Vec3(0, 1, 0), headings[i] * 57.2958f), Vec3(1, 1, 1) * sizes[i], tints[i]);
        }
    }
}
