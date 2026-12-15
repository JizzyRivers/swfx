// The partitions of an original Xbox's disk, and the FATX on them, read from its sectors: #include "engine:disk.as"
//
// It reads an Xbox::Disk: the console's own (Xbox::disk(0)), or a picture of one in memory on any machine. An Xbox's
// hard disks have sectors of 512 bytes, which the partitions here are counted in.
//
//     Xbox::Disk@ disk = Xbox::disk(0);
//     array<XboxPartition@>@ parts = xboxPartitions(disk);
//     for (uint i = 0; i < parts.length(); i++)
//         print(parts[i].name + " " + parts[i].megabytes() + " MB, " + parts[i].device(0));
//     FatxInfo@ fatx = fatxInfo(disk, parts[0]);   // null if it isn't FATX
//
// On the console's own disk, xboxPartitions asks the system where each partition is, as its firmware set them up:
// some firmware keeps a table at the disk's start ("****PARTINFO****"), and some decides by its own settings. On a
// picture of a disk, a table at its start has up to 14 partitions, numbered as it has them; without one, the usual
// seven: E, C, X, Y, Z, then F with the rest of the first 128 GB and G beyond. Writing a table (writeXboxPartitions) changes where the
// partitions are, so afterwards they are formatted with Xbox::format.

// The usual places, in sectors of 512 bytes.
const uint64 kXboxCacheX = 0x400;
const uint64 kXboxCacheSize = 0x177000;
const uint64 kXboxShellC = kXboxCacheX + kXboxCacheSize * 3;
const uint64 kXboxShellSize = 0xFA000;
const uint64 kXboxDataE = kXboxShellC + kXboxShellSize;
const uint64 kXboxDataSize = 0x9896B0;
const uint64 kXboxDriveF = kXboxDataE + kXboxDataSize;
const uint64 kXboxLba28 = 0x0FFFFFFF;   // as far as a disk is read without modified firmware

class XboxPartition
{
    string name;        // "XBOX DATA E", "DRIVE F"
    uint number;        // as "\\Device\\Harddisk0\\Partition" calls it: 1 on
    uint64 start;       // its first sector
    uint64 sectors;     // how many it has

    XboxPartition() {}
    XboxPartition(const string &in name, uint number, uint64 start, uint64 sectors)
    {
        this.name = name;
        this.number = number;
        this.start = start;
        this.sectors = sectors;
    }

    uint64 megabytes() const { return sectors / 2048; }
    string device(uint disk) const { return "\\Device\\Harddisk" + disk + "\\Partition" + number; }
}

// A little-endian number from bytes.
uint64 diskNumber(const string &in bytes, uint at, uint size)
{
    uint64 value = 0;
    for (uint i = 0; i < size; i++)
        value |= uint64(bytes[at + i]) << (8 * i);
    return value;
}

// The same bytes with a little-endian number put in.
string diskPutNumber(const string &in bytes, uint at, uint size, uint64 value)
{
    string made = bytes;
    for (uint i = 0; i < size; i++)
        made[at + i] = uint8((value >> (8 * i)) & 0xFF);
    return made;
}

string diskZeros(uint count)
{
    string made;
    made.resize(count);   // filled with zeros
    return made;
}

// The usual names, by number.
string xboxPartitionName(uint number)
{
    array<string> names = { "XBOX DATA E", "XBOX SHELL C", "XBOX CACHE X", "XBOX CACHE Y", "XBOX CACHE Z", "DRIVE F", "DRIVE G" };
    return number >= 1 && number <= names.length() ? names[number - 1] : "PARTITION " + number;
}

// The partitions. On the console's own disk, as the system has them, which is how its firmware set them up, whether
// or not a table on the disk says so. On a picture of one, as xboxPartitionsOnDisk reads them.
array<XboxPartition@>@ xboxPartitions(Xbox::Disk@ disk)
{
    if (disk is null || disk.isImage)
        return xboxPartitionsOnDisk(disk);
    array<XboxPartition@> parts;
    for (uint number = 1; number <= 14; number++)
    {
        uint64 start, sectors;
        if (Xbox::partition(disk.number, number, start, sectors))
            parts.insertLast(XboxPartition(xboxPartitionName(number), number, start, sectors));
    }
    return parts.length() > 0 ? parts : xboxPartitionsOnDisk(disk);
}

// What the disk itself says: its table at the start if there is one ("****PARTINFO****"), else the usual ones.
array<XboxPartition@>@ xboxPartitionsOnDisk(Xbox::Disk@ disk)
{
    array<XboxPartition@> parts;
    if (disk is null || disk.sectors == 0 || disk.sectorSize != 512)
        return parts;   // an Xbox's hard disks have sectors of 512 bytes
    string first = disk.read(0);
    if (first.substr(0, 16) == "****PARTINFO****")
    {
        for (uint i = 0; i < 14; i++)
        {
            uint at = 48 + i * 32;
            if ((diskNumber(first, at + 16, 4) & 0x80000000) == 0)
                continue;
            uint64 start = diskNumber(first, at + 20, 4) | (diskNumber(first, at + 28, 2) << 32);
            uint64 size = diskNumber(first, at + 24, 4) | (diskNumber(first, at + 30, 2) << 32);
            string name = first.substr(at, 16);
            while (name.length() > 0 && (name[name.length() - 1] == 32 || name[name.length() - 1] == 0))
                name.resize(name.length() - 1);
            parts.insertLast(XboxPartition(name, i + 1, start, size));
        }
        return parts;
    }
    if (disk.sectors < kXboxDriveF)
        return parts;   // too small to be one, without a table
    parts.insertLast(XboxPartition("XBOX DATA E", 1, kXboxDataE, kXboxDataSize));
    parts.insertLast(XboxPartition("XBOX SHELL C", 2, kXboxShellC, kXboxShellSize));
    parts.insertLast(XboxPartition("XBOX CACHE X", 3, kXboxCacheX, kXboxCacheSize));
    parts.insertLast(XboxPartition("XBOX CACHE Y", 4, kXboxCacheX + kXboxCacheSize, kXboxCacheSize));
    parts.insertLast(XboxPartition("XBOX CACHE Z", 5, kXboxCacheX + kXboxCacheSize * 2, kXboxCacheSize));
    uint64 last = disk.sectors < kXboxLba28 ? disk.sectors : kXboxLba28;
    if (last > kXboxDriveF)
        parts.insertLast(XboxPartition("DRIVE F", 6, kXboxDriveF, last - kXboxDriveF));
    if (disk.sectors > kXboxLba28)
        parts.insertLast(XboxPartition("DRIVE G", 7, kXboxLba28, disk.sectors - kXboxLba28));
    return parts;
}

// The usual layout for a disk of so many sectors, as a table would have it: E, C, X, Y, Z, and F with all the rest
// but the last sector, which keeps a copy of the table.
array<XboxPartition@>@ xboxUsualPartitions(uint64 sectors)
{
    array<XboxPartition@> parts;
    parts.insertLast(XboxPartition("XBOX DATA E", 1, kXboxDataE, kXboxDataSize));
    parts.insertLast(XboxPartition("XBOX SHELL C", 2, kXboxShellC, kXboxShellSize));
    parts.insertLast(XboxPartition("XBOX CACHE X", 3, kXboxCacheX, kXboxCacheSize));
    parts.insertLast(XboxPartition("XBOX CACHE Y", 4, kXboxCacheX + kXboxCacheSize, kXboxCacheSize));
    parts.insertLast(XboxPartition("XBOX CACHE Z", 5, kXboxCacheX + kXboxCacheSize * 2, kXboxCacheSize));
    if (sectors > kXboxDriveF + 1)
        parts.insertLast(XboxPartition("DRIVE F", 6, kXboxDriveF, sectors - kXboxDriveF - 1));
    return parts;
}

// The table's sector, for these partitions: by their numbers, up to 14.
string xboxPartitionTable(array<XboxPartition@>@ parts, bool secondDisk = false)
{
    string table = diskZeros(512);
    string magic = "****PARTINFO****";
    for (uint i = 0; i < 16; i++)
        table[i] = magic[i];
    table[16] = secondDisk ? 2 : 1;
    for (uint p = 0; p < parts.length(); p++)
    {
        XboxPartition@ part = parts[p];
        if (part.number < 1 || part.number > 14)
            continue;
        uint at = 48 + (part.number - 1) * 32;
        for (uint i = 0; i < 16; i++)
            table[at + i] = i < part.name.length() ? part.name[i] : 32;
        table = diskPutNumber(table, at + 16, 4, 0x80000000);
        table = diskPutNumber(table, at + 20, 4, part.start & 0xFFFFFFFF);
        table = diskPutNumber(table, at + 24, 4, part.sectors & 0xFFFFFFFF);
        table = diskPutNumber(table, at + 28, 2, part.start >> 32);
        table = diskPutNumber(table, at + 30, 2, part.sectors >> 32);
    }
    return table;
}

// Writes the table at the start of the disk and a copy in its last sector. On the console, the partitions must then be
// dismounted and formatted.
bool writeXboxPartitions(Xbox::Disk@ disk, array<XboxPartition@>@ parts, bool secondDisk = false)
{
    if (disk.sectorSize != 512)
        return false;
    string table = xboxPartitionTable(parts, secondDisk);
    return disk.write(0, table) && disk.write(disk.sectors - 1, table);
}

// What a partition's FATX says of itself.
class FatxInfo
{
    uint volume;              // a number for it, made when it was formatted
    uint sectorsPerCluster;
    uint rootCluster;         // where its first folder starts
    uint64 clusters;          // about how many it holds
    uint fatBytes;            // 2 or 4 for each cluster in its table
    uint clusterBytes() const { return sectorsPerCluster * 512; }
}

// Null if it isn't FATX.
FatxInfo@ fatxInfo(Xbox::Disk@ disk, XboxPartition@ part)
{
    string head = disk.read(part.start);
    if (head.length() < 16 || head.substr(0, 4) != "FATX")
        return null;
    FatxInfo info;
    info.volume = uint(diskNumber(head, 4, 4));
    info.sectorsPerCluster = uint(diskNumber(head, 8, 4));
    info.rootCluster = uint(diskNumber(head, 12, 4));
    if (info.sectorsPerCluster == 0)
        return info;   // as the system formats a very large one, before its size is put right
    info.clusters = part.sectors / info.sectorsPerCluster;
    info.fatBytes = info.clusters < 0xFFF0 ? 2 : 4;
    return info;
}

// The system's formatter leaves a partition over 1 TB with no sectors a cluster: this puts it right, as its size
// says it should be. On the console, dismount the partition first.
bool fatxPutRightClusters(Xbox::Disk@ disk, XboxPartition@ part, uint clusterBytes)
{
    string head = disk.read(part.start);
    if (head.length() < 16 || head.substr(0, 4) != "FATX" || diskNumber(head, 8, 4) != 0)
        return false;
    head = diskPutNumber(head, 8, 4, clusterBytes / 512);
    return disk.write(part.start, head);
}

// The cluster size the system's dashboard gives a partition so big: 16 KB, twice as much for each 256 GB beyond.
uint fatxClusterBytes(uint64 sectors)
{
    uint bytes = 16384;
    uint64 compare = 0x20000000;
    while (sectors > compare)
    {
        compare *= 2;
        bytes *= 2;
    }
    return bytes;
}
