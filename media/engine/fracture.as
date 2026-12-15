// Breaking things: #include "engine:fracture.as"
//
// shatter() breaks a box (a crate, a wall, a pane of glass) into pieces, each a body of its own that falls, tumbles and
// stacks: where the box was, as it was turned and moving, and thrown out from where it was hit. The pieces are the box
// cut up around points scattered in it, more of them near the hit, so it breaks small there and large further away
// (Voronoi cells: each piece is all that is nearer its point than any other). Their outsides are the box's colour and
// the new faces, where it broke, another. Each piece is cut by Mesh.boxCell, in the engine.
//
//     array<Entity@>@ bits = shatter(crate, 12, hitPlace, 4, Color(0.7f, 0.5f, 0.3f), Color(0.9f, 0.8f, 0.6f));
//     ...                                   // each is an Entity: give it a lifetime, a sound when it lands, and so on
//
// The box is the entity's size (or the size given), as SolidBox and cube(Vec3(1, 1, 1)) make it. The original goes.
// The pieces' mass shares out the original's (by how big each is), or 1 a piece if it had none.

array<Entity@>@ shatter(Entity@ thing, uint pieces = 8, Vec3 hit = Vec3(), float push = 3, const Color &in outside = White, const Color &in inside = Color(0.85f, 0.82f, 0.75f), Vec3 size = Vec3())
{
    array<Entity@> made;
    if (thing is null)
        return made;
    pieces = pieces < 2 ? 2 : pieces > 40 ? 40 : pieces;
    if (size.lengthSquared() == 0)
        size = thing.size;
    Vec3 half = size * 0.5f;
    Quat turn = thing.orientation;
    Vec3 middle = thing.place;
    if (hit.lengthSquared() == 0)
        hit = middle;
    Vec3 hitHere = turn.inverse() * (hit - middle);
    hitHere = Vec3(clamp(hitHere.x, -half.x, half.x), clamp(hitHere.y, -half.y, half.y), clamp(hitHere.z, -half.z, half.z));

    // Points to break around: anywhere in it, drawn toward the hit.
    array<Vec3> seeds;
    for (uint i = 0; i < pieces; i++)
    {
        Vec3 p(random(-half.x, half.x), random(-half.y, half.y), random(-half.z, half.z));
        seeds.insertLast(p + (hitHere - p) * (random(0, 1) * random(0, 1) * 1.4f));
    }

    float whole = size.x * size.y * size.z;
    float density = (thing.mass > 0 ? thing.mass : float(pieces)) / max(whole, 1e-6f);
    Vec3 moving = thing.motion;
    for (uint i = 0; i < pieces; i++)
    {
        // The piece nearest this point, cut by the engine; a little smaller than it was, so that the pieces don't begin
        // pressed together and fly apart.
        Mesh@ mesh = Mesh();
        Vec3 centre;
        float volume;
        if (!mesh.boxCell(half, seeds, i, outside, inside, 0.012f, centre, volume))
            continue;
        // Slivers are dust: they go. None is so light that what hits it sends it flying.
        float share = whole / float(pieces);
        if (volume < share * 0.03f)
            continue;
        Entity@ e = Space::spawn(middle + turn * centre);
        e.orientation = turn;
        e.mesh(mesh);
        // Each piece is convex already: one hull, not split.
        e.convex(16, 1);
        e.mass = max(volume, share * 0.25f) * density;
        e.gravity = 1;
        e.friction = 0.7f;
        e.bounce = 0.1f;
        Vec3 away = e.place - hit;
        away = away.lengthSquared() > 1e-6f ? away.normalized() : Vec3(0, 1, 0);
        // Those nearest the hit go fastest.
        float near = 1 / (1 + (e.place - hit).length() * 2);
        e.motion = moving + away * (push * (0.4f + near) * random(0.7f, 1.2f));
        e.turning = Vec3(random(-1, 1), random(-1, 1), random(-1, 1)) * (push * 60 * near);
        made.insertLast(e);
    }
    thing.destroy();
    return made;
}
