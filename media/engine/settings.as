// The original Xbox's own settings and what it is, read from its raw calls: #include "engine:settings.as"
//
//     XboxSettings@ s = xboxSettings();               // language, video, audio, time zone, parental, DVD region
//     s.widescreen = true;
//     saveXboxSettings(s);                            // only what changed is written
//     XboxNetwork@ net = xboxNetwork();               // as saved: DHCP or fixed, the addresses
//     print(xboxRevision() + ", " + xboxEncoder() + ", " + xboxClocks().cpu + " MHz");
//
// Nothing is checked before it is written: a wrong video setting can leave no picture, and the network settings are
// every title's. Elsewhere than an Xbox there is nothing to read, and these give what a console would to begin with.

// --- Little-endian numbers in bytes ---

uint settingNumber(const string &in bytes, uint at = 0)
{
    if (bytes.length() < at + 4)
        return 0;
    return uint(bytes[at]) | (uint(bytes[at + 1]) << 8) | (uint(bytes[at + 2]) << 16) | (uint(bytes[at + 3]) << 24);
}

string settingBytes(uint value)
{
    string made;
    made.resize(4);
    for (uint i = 0; i < 4; i++)
        made[i] = uint8((value >> (8 * i)) & 0xFF);
    return made;
}

// An address as a.b.c.d, as the network keeps it: its first byte first.
string settingAddress(const string &in bytes, uint at = 0)
{
    if (bytes.length() < at + 4)
        return "0.0.0.0";
    return "" + bytes[at] + "." + bytes[at + 1] + "." + bytes[at + 2] + "." + bytes[at + 3];
}

string settingAddressBytes(const string &in address)
{
    array<string>@ parts = address.split(".");
    string made;
    made.resize(4);
    for (uint i = 0; i < 4; i++)
        made[i] = i < parts.length() ? uint8(parseInt(parts[i])) : 0;
    return made;
}

// --- The dashboard's settings ---

class XboxSettings
{
    uint language;                 // 1 English, 2 Japanese, 3 German, 4 French, 5 Spanish, 6 Italian, 7 Korean, 8 Chinese, 9 Portuguese
    bool widescreen, letterbox;
    bool hd480p, hd720p, hd1080i;  // which the television may be sent
    bool pal60;                    // 60 Hz on a PAL console
    uint audio;                    // 0 stereo, 1 mono, 2 surround
    bool ac3, dts;                 // what may go out as it is, to a receiver
    int timeZoneMinutes;           // behind universal time; Daylight saving moves it by daylightMinutes
    string standardName, daylightName;
    int standardMinutes, daylightMinutes;
    array<uint> standardDate = { 0, 0, 0, 0 }, daylightDate = { 0, 0, 0, 0 };   // month, week, day of the week, hour
    bool noDaylightSaving;
    bool autoOff;                  // after six hours of nothing
    uint gamesRating, moviesRating;   // parental control: 0 for all
    uint parentalPassword;         // as the dashboard keeps it: four buttons
    uint dvdRegion;
    uint videoRaw, audioRaw, miscRaw;  // as they were read, with any flags not named here
}

string xboxLanguageName(uint language)
{
    array<string> names = { "Unknown", "English", "Japanese", "German", "French", "Spanish", "Italian", "Korean", "Chinese", "Portuguese" };
    return language < names.length() ? names[language] : "Unknown";
}

string settingText(const string &in bytes)
{
    string made = bytes;
    while (made.length() > 0 && made[made.length() - 1] == 0)
        made.resize(made.length() - 1);
    return made;
}

XboxSettings@ xboxSettings()
{
    XboxSettings s;
    s.timeZoneMinutes = int(settingNumber(Xbox::setting(0)));
    s.standardName = settingText(Xbox::setting(1));
    string standard = Xbox::setting(2);
    s.standardMinutes = int(settingNumber(Xbox::setting(3)));
    s.daylightName = settingText(Xbox::setting(4));
    string daylight = Xbox::setting(5);
    s.daylightMinutes = int(settingNumber(Xbox::setting(6)));
    for (uint i = 0; i < 4; i++)
    {
        s.standardDate[i] = i < standard.length() ? standard[i] : 0;
        s.daylightDate[i] = i < daylight.length() ? daylight[i] : 0;
    }
    s.language = settingNumber(Xbox::setting(7));
    s.videoRaw = settingNumber(Xbox::setting(8));
    s.widescreen = (s.videoRaw & 0x01) != 0;
    s.hd720p = (s.videoRaw & 0x02) != 0;
    s.hd1080i = (s.videoRaw & 0x04) != 0;
    s.hd480p = (s.videoRaw & 0x08) != 0;
    s.letterbox = (s.videoRaw & 0x10) != 0;
    s.pal60 = (s.videoRaw & 0x40) != 0;
    s.audioRaw = settingNumber(Xbox::setting(9));
    s.audio = s.audioRaw & 0xFFFF;
    s.ac3 = (s.audioRaw & 0x10000) != 0;
    s.dts = (s.audioRaw & 0x20000) != 0;
    s.gamesRating = settingNumber(Xbox::setting(10));
    s.parentalPassword = settingNumber(Xbox::setting(11));
    s.moviesRating = settingNumber(Xbox::setting(12));
    s.miscRaw = settingNumber(Xbox::setting(17));
    s.autoOff = (s.miscRaw & 0x01) != 0;
    s.noDaylightSaving = (s.miscRaw & 0x02) != 0;
    s.dvdRegion = settingNumber(Xbox::setting(18));
    return s;
}

// Writes those that are different from what the console has now. False if any couldn't be.
bool saveXboxSettings(XboxSettings@ s)
{
    XboxSettings@ was = xboxSettings();
    bool fine = true;
    uint video = (s.videoRaw & ~uint(0x5F)) | (s.widescreen ? 0x01 : 0) | (s.hd720p ? 0x02 : 0) | (s.hd1080i ? 0x04 : 0) | (s.hd480p ? 0x08 : 0) |
                 (s.letterbox ? 0x10 : 0) | (s.pal60 ? 0x40 : 0);
    uint audio = (s.audioRaw & ~uint(0x3FFFF)) | (s.audio & 0xFFFF) | (s.ac3 ? 0x10000 : 0) | (s.dts ? 0x20000 : 0);
    uint misc = (s.miscRaw & ~uint(0x03)) | (s.autoOff ? 0x01 : 0) | (s.noDaylightSaving ? 0x02 : 0);
    array<uint> index = { 7, 8, 9, 10, 11, 12, 17, 18, 0, 3, 6 };
    array<uint> now = { s.language, video, audio, s.gamesRating, s.parentalPassword, s.moviesRating, misc, s.dvdRegion, uint(s.timeZoneMinutes), uint(s.standardMinutes), uint(s.daylightMinutes) };
    array<uint> before = { was.language, was.videoRaw, was.audioRaw, was.gamesRating, was.parentalPassword, was.moviesRating, was.miscRaw, was.dvdRegion,
                           uint(was.timeZoneMinutes), uint(was.standardMinutes), uint(was.daylightMinutes) };
    for (uint i = 0; i < index.length(); i++)
    {
        if (now[i] != before[i])
            fine = Xbox::setSetting(index[i], settingBytes(now[i]), Xbox::settingType(index[i]) == 0 ? 4 : Xbox::settingType(index[i])) && fine;
    }
    return fine;
}

// --- The network, as the system keeps it ---

class XboxNetwork
{
    bool fixedAddress;    // its own address; otherwise DHCP gives one
    bool fixedNames;      // its own name servers
    string address = "0.0.0.0", mask = "0.0.0.0", gateway = "0.0.0.0", dns1 = "0.0.0.0", dns2 = "0.0.0.0";
    bool newer;           // the second layout ("XBV2"), as later dashboards keep it
}

const uint kNetV2Tag = 0x58425632;   // "XBV2"

XboxNetwork@ xboxNetwork()
{
    XboxNetwork n;
    string block = Xbox::netConfig;
    if (block.length() < 0x5C)
        return n;
    n.newer = settingNumber(block, 0x3C) == kNetV2Tag;
    uint at = n.newer ? 0x48 : 0x14;
    n.address = settingAddress(block, at);
    n.mask = settingAddress(block, at + 4);
    n.gateway = settingAddress(block, at + 8);
    n.dns1 = settingAddress(block, at + 12);
    n.dns2 = settingAddress(block, at + 16);
    uint flags = settingNumber(block, 0x40);
    n.fixedAddress = (flags & 0x04) != 0;
    n.fixedNames = (flags & 0x08) != 0;
    return n;
}

// Saves them; they are used once the network starts again (Xbox::restartNetwork).
bool saveXboxNetwork(XboxNetwork@ n)
{
    string block = Xbox::netConfig;
    if (block.length() < 0x5C)
        return false;
    bool newer = settingNumber(block, 0x3C) == kNetV2Tag;
    uint at = newer ? 0x48 : 0x14;
    array<string> parts = { n.address, n.mask, n.gateway, n.dns1, n.dns2 };
    for (uint p = 0; p < parts.length(); p++)
    {
        string bytes = settingAddressBytes(parts[p]);
        for (uint i = 0; i < 4; i++)
            block[at + p * 4 + i] = bytes[i];
    }
    uint flags = (settingNumber(block, 0x40) & ~uint(0x0C)) | (n.fixedAddress ? 0x04 : 0) | (n.fixedNames ? 0x08 : 0);
    string flagBytes = settingBytes(flags);
    for (uint i = 0; i < 4; i++)
        block[0x40 + i] = flagBytes[i];
    return Xbox::setNetConfig(block);
}

// What the network is using now: the address DHCP gave, say.
XboxNetwork@ xboxNetworkNow()
{
    XboxNetwork n;
    string status = Xbox::netStatus;
    if (status.length() < 28)
        return n;
    n.address = settingAddress(status, 4);
    n.mask = settingAddress(status, 8);
    n.gateway = settingAddress(status, 12);
    n.dns1 = settingAddress(status, 16);
    n.dns2 = settingAddress(status, 20);
    return n;
}

// --- What the console is ---

// "1.0" to "1.6b", "Debug kit", "Development kit", or "Unknown": from the system controller's version, the video chip
// and, on a 1.6, its memory.
string xboxRevision()
{
    string version = "";
    for (uint i = 0; i < 3; i++)
    {
        int c = Xbox::busRead(0x20, 0x01);
        version += " ";
        version[i] = uint8(c < 0 ? 63 : c);
    }
    if (version == "01D" || version == "D01" || version == "1D0" || version == "0D1")
        return "Development kit";
    if (version == "DBG" || version == "B11")
        return "Debug kit";
    if (version == "P01")
        return "1.0";
    if (version == "P05")
        return "1.1";
    if (version == "P11" || version == "1P1" || version == "11P")
        return Xbox::busRead(0xD4, 0x00, true) >= 0 ? "1.4 or 1.5" : "1.2 or 1.3";
    if (version == "P2L")
        return ((Xbox::peek(0xFD101000) >> 18) & 3) == 3 ? "1.6b" : "1.6";
    return "Unknown";
}

// The chip that makes the picture: Conexant, Focus or Xcalibur.
string xboxEncoder()
{
    if (!Xbox::available)
        return "Unknown";
    if (Xbox::busRead(0x8A, 0x00) >= 0)
        return "Conexant";
    if (Xbox::busRead(0xD4, 0x00) >= 0)
        return "Focus";
    return "Xcalibur";
}

class XboxClocks
{
    double cpu, fsb, memory, gpu;   // MHz
}

// How fast its chips run, as their own registers say: changed on an overclocked console.
XboxClocks@ xboxClocks()
{
    XboxClocks c;
    if (!Xbox::available)
        return c;
    const double crystal = 16.6666667;
    uint pll = Xbox::pciRead(0, 3, 0, 0x6C);
    uint div = pll & 0xFF, mult = (pll >> 8) & 0xFF;
    if (div > 0 && mult > 0)
    {
        c.fsb = crystal * double(mult) / double(div);
        uint fsbMulti = (pll >> 16) & 0x0F, memDiv = (pll >> 20) & 0x0F;
        if (fsbMulti > 0 && memDiv > 0)
            c.memory = c.fsb * double(fsbMulti) / double(memDiv);
    }
    // The processor's multiplier, a tenth at a time, from how it was told to start.
    array<uint> pattern = { 0x01, 0x05, 0x02, 0x06, 0x00, 0x04, 0x0B, 0x0F, 0x09, 0x0D, 0x0A, 0x26, 0x20, 0x24, 0x2B, 0x2F, 0x2A, 0x2C };
    array<uint> tenths = { 30, 35, 40, 45, 50, 55, 60, 65, 70, 75, 80, 85, 90, 95, 100, 105, 130, 140 };
    uint bits = uint((Xbox::msr(0x2A) >> 22) & 0x2F);
    for (uint i = 0; i < pattern.length(); i++)
    {
        if (pattern[i] == bits)
            c.cpu = c.fsb * double(tenths[i]) / 10.0;
    }
    uint nv = Xbox::peek(0xFD680500);
    uint m = nv & 0xFF, n = (nv >> 8) & 0xFF, p = (nv >> 16) & 0x07;
    if (m > 0)
        c.gpu = double(n) * crystal / double(1 << p) / double(m);
    return c;
}

class XboxRefurb
{
    uint powerOns;          // how many times it has been turned on
    double firstOn;         // when it was first set up: seconds since 1970, universal time; 0 if it doesn't say
}

// As the system counts them. Null if it can't say.
XboxRefurb@ xboxRefurb()
{
    uint powerOns;
    uint64 firstSet;
    if (!Xbox::refurb(powerOns, firstSet))
        return null;
    XboxRefurb r;
    r.powerOns = powerOns;
    r.firstOn = firstSet > 0 ? double(firstSet) / 10000000.0 - 11644473600.0 : 0;
    return r;
}

// --- The picture ---

class XboxVideoMode
{
    uint width, height;
    bool progressive, widescreen;
    string name;
    XboxVideoMode() {}
    XboxVideoMode(uint w, uint h, bool p, bool wide, const string &in n) { width = w; height = h; progressive = p; widescreen = wide; name = n; }
}

// The modes the dashboard's settings allow, on the cable that is in: those beyond 480 lines only with component (HDTV).
array<XboxVideoMode@>@ xboxVideoModes()
{
    array<XboxVideoMode@> modes;
    XboxSettings@ s = xboxSettings();
    bool pal = Xbox::text(Xbox::Text::Video) == "PAL";
    bool hd = Xbox::text(Xbox::Text::Cable) == "Component";
    if (pal && !s.pal60)
        modes.insertLast(XboxVideoMode(640, 576, false, s.widescreen, "576i (50 Hz)"));
    else
        modes.insertLast(XboxVideoMode(640, 480, false, s.widescreen, "480i"));
    if (hd && s.hd480p)
        modes.insertLast(XboxVideoMode(720, 480, true, s.widescreen, "480p"));
    if (hd && s.hd720p)
        modes.insertLast(XboxVideoMode(1280, 720, true, true, "720p"));
    if (hd && s.hd1080i)
        modes.insertLast(XboxVideoMode(1920, 1080, false, true, "1080i"));
    return modes;
}

bool setXboxVideoMode(XboxVideoMode@ mode) { return Xbox::setVideoMode(mode.width, mode.height, mode.progressive, mode.widescreen); }

// Each colour through a curve: brightness and contrast about 1 as they are, gamma 1 straight.
bool setXboxPicture(float brightness = 1, float contrast = 1, float gamma = 1)
{
    array<uint> ramp(256);
    for (uint i = 0; i < 256; i++)
    {
        float v = pow(float(i) / 255.0f, 1.0f / (gamma > 0.05f ? gamma : 0.05f));
        v = (v - 0.5f) * contrast + 0.5f;
        v *= brightness;
        ramp[i] = uint(v <= 0 ? 0 : v >= 1 ? 255 : v * 255.0f + 0.5f);
    }
    return Xbox::setGamma(ramp, ramp, ramp);
}
