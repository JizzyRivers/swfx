// Cameras that move themselves: #include "engine:camera.as"
//
// A CameraRig turns with the mouse (while the right button is held, or always if the mouse is locked) and the right
// stick, and puts Space's camera where it says each update. It can be:
//   CameraFree         flying about: moved by the move keys or left stick, up with E, down with Q
//   CameraOrbit        going round a place, as a model viewer does: the wheel brings it nearer or takes it away
//   CameraFirstPerson  at an entity's eyes, as it turns; the entity faces where it looks
//   CameraThirdPerson  behind an entity and above it, kept out of walls
//
//     CameraRig cam(CameraThirdPerson);
//     @cam.follow = hero;
//     ...each update: cam.update(dt);
//     hero.place += cam.flatForward() * -Input::move.y * speed * dt + cam.flatRight() * Input::move.x * speed * dt;

enum CameraMode
{
    CameraFree,
    CameraOrbit,
    CameraFirstPerson,
    CameraThirdPerson
}

class CameraRig
{
    CameraMode mode;
    Entity@ follow;              // for first and third person
    Vec3 place;                  // where it is: set it for a free camera to begin there
    Vec3 target;                 // what an orbit goes round
    float yaw = 0;               // degrees turned about up; 0 looks along -z, as a camera at first does
    float pitch = -15;           // degrees looking up, or down below 0
    float distance = 6;          // from what it goes round or follows
    float nearest = 1.5f, farthest = 60;
    float height = 1.6f;         // of the eyes, or what third person looks at, above the entity's place
    float ahead = 0.35f;         // first person: how far in front of the entity's middle the eyes are, out of its head
    float angle = 60;            // degrees seen from top to bottom
    float speed = 6;             // metres a second, flying
    float lookSpeed = 0.15f;     // degrees for each unit the mouse moves
    float stickSpeed = 140;      // degrees a second at the stick's edge
    float smoothing = 0;         // 0 snaps; up to 1, it eases after where it should be
    bool invertY = false;
    bool collide = true;         // third person: kept in front of walls
    float radius = 0.25f;        // how thick it is, for that
    private Vec3 eye;
    private bool placed = false;

    CameraRig(CameraMode mode = CameraFree)
    {
        this.mode = mode;
        pitch = mode == CameraOrbit || mode == CameraThirdPerson ? -20.0f : mode == CameraFirstPerson ? 0.0f : -15.0f;
    }

    // Which way it looks.
    Vec3 forward() const
    {
        float y = yaw * 0.0174532925f, p = pitch * 0.0174532925f;
        return Vec3(-sin(y) * cos(p), sin(p), -cos(y) * cos(p));
    }

    // The same, along the ground: for moving what walks.
    Vec3 flatForward() const
    {
        float y = yaw * 0.0174532925f;
        return Vec3(-sin(y), 0, -cos(y));
    }

    Vec3 flatRight() const
    {
        float y = yaw * 0.0174532925f;
        return Vec3(cos(y), 0, -sin(y));
    }

    Vec3 get_eyePlace() const property { return eye; }

    // Turned by the mouse and the right stick, moved as its mode moves, and Space's camera put there.
    void update(float dt)
    {
        // Looking.
        Vec2 turn;
        if (Input::mouseDown(1) || mode == CameraFirstPerson)
            turn = Input::mouseMove * lookSpeed;
        Vec2 stick = Input::padRight(0);
        turn += Vec2(stick.x, -stick.y) * stickSpeed * dt;
        if (mode == CameraOrbit && Input::mouseDown(0))
            turn += Input::mouseMove * lookSpeed;
        yaw = wrap(yaw - turn.x, -180, 180);
        pitch = clamp(pitch - (invertY ? -turn.y : turn.y), -85, 85);

        Vec3 at;
        Vec3 look = forward();
        if (mode == CameraFree)
        {
            Vec2 move = Input::move;
            Vec3 right = flatRight();
            float rise = (Input::key("E") ? 1.0f : 0.0f) - (Input::key("Q") ? 1.0f : 0.0f);
            place += (look * -move.y + right * move.x + Vec3(0, rise, 0)) * speed * dt;
            at = place;
        }
        else if (mode == CameraOrbit)
        {
            distance = clamp(distance * pow(0.9f, Input::wheel), nearest, farthest);
            at = target - look * distance;
        }
        else if (follow !is null)
        {
            Vec3 head = follow.worldPlace + Vec3(0, height, 0);
            if (mode == CameraFirstPerson)
            {
                at = head + flatForward() * ahead;
                follow.orientation = Quat(Vec3(0, 1, 0), yaw + 180);
            }
            else
            {
                distance = clamp(distance * pow(0.9f, Input::wheel), nearest, farthest);
                at = head - look * distance;
                Vec3 hit, normal;
                if (collide && Space::sphereCast(head, at, radius, hit, normal, 0xFFFF, follow))
                    at = hit;
            }
        }
        else
        {
            at = place;
        }

        // Eased, if asked, so a jolt doesn't shake the picture.
        float keep = placed ? clamp(smoothing, 0, 0.98f) : 0;
        eye = eye * keep + at * (1 - keep);
        placed = true;
        place = mode == CameraFree ? at : eye;
        Space::camera(eye, eye + look, angle);
    }
}
