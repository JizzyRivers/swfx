// Pictures from an atlas, by name: many pictures packed into one by cook picture atlas, which writes where each is in a
// .json beside it. One picture to load, and drawing many of them costs as little as drawing one.
//
//     #include "engine:atlas.as"
//     Atlas things("asset:things.json");
//     things.draw(c, "coin", 100, 80);              // at its own size, where its picture's top left would be
//     things.draw(c, "coin", 100, 80, 64, 64);      // as big as asked
//
// A picture trimmed as it was packed is drawn where it was in its picture, so frames stay lined up.

class Atlas
{
    Texture@ image;
    private Json@ pictures;

    Atlas(const string &in name)
    {
        Json@ j = Json();
        string error;
        if (!j.parse(Assets::read(name), error))
        {
            print("Atlas " + name + ": " + error);
            @pictures = Json();
            return;
        }
        @pictures = j["pictures"];
        // The image is named as it is beside the .json.
        int folder = max(int(name.findLast("/")), int(name.findLast(":")));
        @image = Assets::texture(name.substr(0, folder + 1) + j["image"].text());
    }

    bool has(const string &in name) const { return pictures.has(name); }

    // How big the picture was before it was packed.
    float width(const string &in name) const { return float(pictures[name][6].number()); }
    float height(const string &in name) const { return float(pictures[name][7].number()); }

    // The names of the pictures in it.
    array<string>@ names() const
    {
        array<string> all;
        for (uint i = 0; i < pictures.count; i++)
            all.insertLast(pictures.key(i));
        return all;
    }

    void draw(Canvas@ c, const string &in name, float x, float y, const Color &in tint = White) const
    {
        draw(c, name, x, y, width(name), height(name), tint);
    }

    // Stretched to w by h: the picture's own size becomes that.
    void draw(Canvas@ c, const string &in name, float x, float y, float w, float h, const Color &in tint = White) const
    {
        Json@ p = pictures[name];
        if (p.isNull || image is null)
            return;
        float sx = w / float(p[6].number(1)), sy = h / float(p[7].number(1));
        c.imagePart(image, x + float(p[4].number()) * sx, y + float(p[5].number()) * sy, float(p[2].number()) * sx, float(p[3].number()) * sy,
                    float(p[0].number()), float(p[1].number()), float(p[2].number()), float(p[3].number()), tint);
    }
}
