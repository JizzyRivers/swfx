// Commands to an original Xbox's disks by their ATA registers, over the console's ports: #include "engine:ata.as"
//
//     AtaIdentity@ id = ataIdentify(0);                  // the hard disk; 1 is the DVD drive
//     if (id !is null) print(id.model + " " + id.serial + ", " + id.megabytes() + " MB, locked " + id.locked);
//     array<AtaHealth@>@ smart = ataHealth();             // SMART: what the disk says of its own health
//     int celsius = ataTemperature();                     // -1 if it doesn't say
//     ataStandby();                                       // spins it down
//
// Each command runs as one with Xbox::portSteps, with the disk's interrupt held off and its own turned off meanwhile,
// so the system's driver neither comes between nor hears of it. Those here only read, or rest the disk. ataCommand
// sends any other, as it is given: some lock a disk for good.

const uint kAtaData = 0x1F0;
const uint kAtaFeatures = 0x1F1;    // the error, when read
const uint kAtaCount = 0x1F2;
const uint kAtaLbaLow = 0x1F3;
const uint kAtaLbaMid = 0x1F4;
const uint kAtaLbaHigh = 0x1F5;
const uint kAtaDevice = 0x1F6;
const uint kAtaCommand = 0x1F7;     // the status, when read
const uint kAtaControl = 0x3F6;

const uint kAtaBusy = 0x80;
const uint kAtaReady = 0x08;        // data to move
const uint kAtaError = 0x01;

class AtaResult
{
    bool done;          // it finished, without an error
    uint status;
    uint error;
    uint count;         // the count register after it: a power mode, for one
    string data;        // a sector, for a command that gives one
}

void ataStep(array<uint>@ steps, Xbox::PortStep step, uint port, uint value = 0, uint mask = 0)
{
    steps.insertLast(uint(step));
    steps.insertLast(port);
    steps.insertLast(value);
    steps.insertLast(mask);
}

// Sends any: the registers, then the command; a sector read back if it gives one. drive is 0 for the hard disk and
// 1 for the DVD drive. Some lock a disk for good, or worse: nothing is checked.
AtaResult@ ataCommand(uint drive, uint command, uint features = 0, uint count = 0, uint lbaLow = 0, uint lbaMid = 0, uint lbaHigh = 0, bool readsSector = false)
{
    return ataRun(drive, command, features, count, lbaLow, lbaMid, lbaHigh, readsSector);
}

// The steps of one, as Xbox::portSteps runs them.
AtaResult@ ataRun(uint drive, uint command, uint features, uint count, uint lbaLow, uint lbaMid, uint lbaHigh, bool readsSector)
{
    AtaResult result;
    array<uint> steps;
    ataStep(steps, Xbox::PortStep::Out8, kAtaControl, 0x02);                          // its interrupt off
    ataStep(steps, Xbox::PortStep::WaitFor, kAtaCommand, 0, kAtaBusy);
    ataStep(steps, Xbox::PortStep::Out8, kAtaDevice, 0xA0 | (drive << 4));
    ataStep(steps, Xbox::PortStep::Stall, 0, 2);
    ataStep(steps, Xbox::PortStep::WaitFor, kAtaCommand, 0, kAtaBusy);
    ataStep(steps, Xbox::PortStep::Out8, kAtaFeatures, features);
    ataStep(steps, Xbox::PortStep::Out8, kAtaCount, count);
    ataStep(steps, Xbox::PortStep::Out8, kAtaLbaLow, lbaLow);
    ataStep(steps, Xbox::PortStep::Out8, kAtaLbaMid, lbaMid);
    ataStep(steps, Xbox::PortStep::Out8, kAtaLbaHigh, lbaHigh);
    ataStep(steps, Xbox::PortStep::Out8, kAtaCommand, command);
    ataStep(steps, Xbox::PortStep::Stall, 0, 2);
    ataStep(steps, Xbox::PortStep::WaitFor, kAtaCommand, 0, kAtaBusy);
    ataStep(steps, Xbox::PortStep::In8, kAtaCommand);                                // 0: the status
    ataStep(steps, Xbox::PortStep::In8, kAtaFeatures);                               // 1: the error
    ataStep(steps, Xbox::PortStep::In8, kAtaCount);                                  // 2: the count
    if (readsSector)
        ataStep(steps, Xbox::PortStep::ReadWords, kAtaData, 256);                    // 3 on: the sector
    ataStep(steps, Xbox::PortStep::In8, kAtaCommand);                                // last: the status, which clears it
    ataStep(steps, Xbox::PortStep::Out8, kAtaDevice, 0xA0);                          // the hard disk again, as the driver left it
    ataStep(steps, Xbox::PortStep::Out8, kAtaControl, 0x00);                         // its interrupt on again
    array<uint> read;
    bool waited = Xbox::portSteps(steps, read);
    if (read.length() < 4)
        return result;
    result.status = read[0];
    result.error = read[1];
    result.count = read[2];
    result.done = waited && (result.status & kAtaError) == 0;
    if (readsSector && read.length() >= 3 + 256)
    {
        if ((result.status & kAtaReady) == 0)
            result.done = false;
        result.data.resize(512);
        for (uint i = 0; i < 256; i++)
        {
            result.data[i * 2] = uint8(read[3 + i] & 0xFF);
            result.data[i * 2 + 1] = uint8(read[3 + i] >> 8);
        }
    }
    return result;
}

// One that only reads, or rests the disk: it needn't be asked for.
AtaResult@ ataSafely(uint drive, uint command, uint features, uint count, uint lbaLow, uint lbaMid, uint lbaHigh, bool readsSector)
{
    return ataRun(drive, command, features, count, lbaLow, lbaMid, lbaHigh, readsSector);
}

// Text in IDENTIFY's words: two characters each, the first in the high byte.
string ataText(const string &in data, uint firstWord, uint words)
{
    string made;
    for (uint i = 0; i < words; i++)
    {
        uint at = (firstWord + i) * 2;
        made += " ";
        made[made.length() - 1] = data[at + 1];
        made += " ";
        made[made.length() - 1] = data[at];
    }
    while (made.length() > 0 && (made[made.length() - 1] == 32 || made[made.length() - 1] == 0))
        made.resize(made.length() - 1);
    while (made.length() > 0 && made[0] == 32)
        made = made.substr(1);
    return made;
}

uint ataWord(const string &in data, uint word) { return uint(data[word * 2]) | (uint(data[word * 2 + 1]) << 8); }

class AtaIdentity
{
    string model, serial, firmware;
    uint64 sectors;           // as many as it can reach, by 48-bit addresses if it has them
    bool lba48;
    bool securityOn;          // it has a password
    bool locked;              // and must be given it before it can be read
    bool frozen;              // nothing about its password can change until it is turned off and on
    string data;              // all 512 bytes
    uint64 megabytes() const { return sectors / 2048; }
}

AtaIdentity@ ataReadIdentity(const string &in data)
{
    AtaIdentity id;
    id.data = data;
    id.serial = ataText(data, 10, 10);
    id.firmware = ataText(data, 23, 4);
    id.model = ataText(data, 27, 20);
    id.lba48 = (ataWord(data, 83) & 0x0400) != 0;
    uint64 lba28 = uint64(ataWord(data, 60)) | (uint64(ataWord(data, 61)) << 16);
    uint64 lba48 = uint64(ataWord(data, 100)) | (uint64(ataWord(data, 101)) << 16) | (uint64(ataWord(data, 102)) << 32);
    id.sectors = id.lba48 && lba48 > 0 ? lba48 : lba28;
    uint security = ataWord(data, 128);
    id.securityOn = (security & 0x02) != 0;
    id.locked = (security & 0x04) != 0;
    id.frozen = (security & 0x08) != 0;
    return id;
}

// What a drive says of itself: 0 the hard disk, 1 the DVD drive. Null if it doesn't answer.
AtaIdentity@ ataIdentify(uint drive = 0)
{
    AtaResult@ r = ataSafely(drive, drive == 1 ? 0xA1 : 0xEC, 0, 0, 0, 0, 0, true);
    return r.done ? ataReadIdentity(r.data) : null;
}

// One of the things a disk keeps of its own health.
class AtaHealth
{
    uint id;          // 5 sectors moved aside, 9 hours on, 194 temperature, 197 sectors waiting to be moved...
    uint value;       // now, out of 100 or 253 as the disk has it: lower is worse
    uint worst;
    uint threshold;   // at or below this, it is failing
    uint64 raw;
}

// SMART's attributes, with their thresholds. Empty if it hasn't SMART, or it is off.
array<AtaHealth@>@ ataHealth(uint drive = 0)
{
    array<AtaHealth@> made;
    AtaResult@ values = ataSafely(drive, 0xB0, 0xD0, 0, 0, 0x4F, 0xC2, true);
    AtaResult@ limits = ataSafely(drive, 0xB0, 0xD1, 0, 0, 0x4F, 0xC2, true);
    if (!values.done)
        return made;
    for (uint i = 0; i < 30; i++)
    {
        uint at = 2 + i * 12;
        if (values.data[at] == 0)
            continue;
        AtaHealth h;
        h.id = values.data[at];
        h.value = values.data[at + 3];
        h.worst = values.data[at + 4];
        h.raw = diskRaw(values.data, at + 5);
        for (uint k = 0; limits.done && k < 30; k++)
        {
            if (limits.data[2 + k * 12] == h.id)
                h.threshold = limits.data[2 + k * 12 + 1];
        }
        made.insertLast(h);
    }
    return made;
}

uint64 diskRaw(const string &in data, uint at)
{
    uint64 value = 0;
    for (uint i = 0; i < 6; i++)
        value |= uint64(data[at + i]) << (8 * i);
    return value;
}

// Degrees Celsius, from SMART; -1 if it doesn't say.
int ataTemperature(uint drive = 0)
{
    array<AtaHealth@>@ all = ataHealth(drive);
    for (uint i = 0; i < all.length(); i++)
    {
        if (all[i].id == 194 || all[i].id == 190)
            return int(all[i].raw & 0xFF);
    }
    return -1;
}

// Spins it down now; it spins up again when it is next read.
bool ataStandby(uint drive = 0) { return ataSafely(drive, 0xE0, 0, 0, 0, 0, 0, false).done; }

// 0x00 resting, 0x80 idle, 0xFF spinning; -1 if it can't be told.
int ataPowerMode(uint drive = 0)
{
    AtaResult@ r = ataSafely(drive, 0xE5, 0, 0, 0, 0, 0, false);
    return r.done ? int(r.count) : -1;
}
