// SPDX-FileCopyrightText:  2021-2026 The DOSBox Staging Team
// SPDX-FileCopyrightText:  2002-2021 The DOSBox Team
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 dosbox-automation contributors

#ifndef DOSBOX_DRIVES_H
#define DOSBOX_DRIVES_H

#include "dosbox.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "config/setup.h"
#include "dos/archive/archive_cache.h"
#include "dos/archive/archive_source.h"
#include "dos/archive/archive_tree.h"
#include "dos/archive/sidecar_record.h"
#include "dos/dos.h"
#include "dos/dos_names.h"
#include "dos/dos_system.h"
#include "dos/programs/mount_policy.h"

// GCC throws a warning about non-virtual destructor for std::enable_shared_from_this
// This is normally a helpful warning. Ex: If DOS_Drive had a non-virtual destructor, it would be a problem.
// In this case, it is safe so hide the warning for this file.
// It gets restored at the end.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wnon-virtual-dtor"

void Set_Label(const char* const input, char* const output, bool cdrom);
std::string To_Label(const char* name);
// A label kept in 8.3 form as the 11 bytes of its root entry, blank padded.
std::string LabelAsRootEntryName(std::string_view label);
bool filename_not_8x3(const char *n);
bool filename_not_strict_8x3(const char *n);

char *VFILE_Generate_8x3(const char *name, const unsigned int onpos);

class imageDisk; // forward declare

class DriveManager {
public:
	using filesystem_images_t = std::vector<std::shared_ptr<DOS_Drive>>;
	struct DriveInfo {
		filesystem_images_t disks = {};
		uint16_t current_disk     = 0;
	};
	using drive_infos_t = std::array<DriveInfo, DOS_DRIVES>;

	static void AppendFilesystemImages(const int drive,
	                                   const filesystem_images_t& filesystem_images);

	static void RegisterFilesystemImage(const int drive,
	                                    std::shared_ptr<DOS_Drive> filesystem_image);

	static const filesystem_images_t& GetFilesystemImages(int drive);
	static void InitializeDrive(int drive);
	static int UnmountDrive(int drive);
//	static void CycleDrive(bool pressed);
//	static void CycleDisk(bool pressed);
	static void CycleDisks(int drive, bool notify);
	// The Ctrl+F4 position follows a swap to a listed image (ada-99u7).
	static void SelectDisk(int drive, size_t index);
	static void CycleAllDisks(void);
	static char *GetDrivePosition(int drive);

	static void Init();
	// Drops every drive's images, as DOS clears its drives.
	static void ReleaseAll();

private:
	static drive_infos_t drive_infos;
};

// Must be constructed with a shared_ptr as it uses weak_from_this()
class localDrive : public DOS_Drive,
                   public std::enable_shared_from_this<localDrive> {
public:
	localDrive(const char* startdir, uint16_t _bytes_sector,
	           uint8_t _sectors_cluster, uint16_t _total_clusters,
	           uint16_t _free_clusters, uint8_t _mediaid,
	           bool _readonly, bool _always_open_ro_files = false);
	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	FILE* GetHostFilePtr(const char* const name, const char* const type);
	std::string MapDosToHostFilename(const char* const dos_name);
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst = false) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, const FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* _bytes_sector, uint8_t* _sectors_cluster,
	                    uint16_t* _total_clusters,
	                    uint16_t* _free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte(void) override;
	bool IsReadOnly() const override { return readonly; }
	bool IsRemote(void) override;
	bool IsRemovable(void) override;
	Bits UnMount(void) override;
	const char* GetBasedir() const
	{
		return basedir;
	}

	std::unordered_map<std::string, DosDateTime> timestamp_cache = {};

protected:
	char basedir[CROSS_LEN] = "";
	struct {
		char srch_dir[CROSS_LEN] = "";
	} srchInfo[MAX_OPENDIRS];

	// The engine's own folders and files below basedir (ada-g2q4).
	MountPolicy::HiddenPaths hidden_paths = {};
	// A host path that does not convert counts as hidden.
	bool IsHidden(const std::string& host_path) const;

private:
	void MaybeLogFilesystemProtection(const std::string& filename);
	bool FileIsReadOnly(const char* name);
	bool FileOrDriveIsReadOnly(const char* name);
	const bool readonly;
	const bool always_open_ro_files;
	std::unordered_set<std::string> write_protected_files;
	struct {
		uint16_t bytes_sector;
		uint8_t sectors_cluster;
		uint16_t total_clusters;
		uint16_t free_clusters;
		uint8_t mediaid;
	} allocation;
};

#ifdef _MSC_VER
#pragma pack (1)
#endif
struct bootstrap {
	uint8_t  nearjmp[3];
	uint8_t  oemname[8];
	uint16_t bytespersector;
	uint8_t  sectorspercluster;
	uint16_t reservedsectors;
	uint8_t  fatcopies;
	uint16_t rootdirentries;
	uint16_t totalsectorcount;
	uint8_t  mediadescriptor;
	uint16_t sectorsperfat;
	uint16_t sectorspertrack;
	uint16_t headcount;
	/* 32-bit FAT extensions */
	uint32_t hiddensectorcount;
	uint32_t totalsecdword;
	uint8_t  bootcode[474];
	uint8_t  magic1; /* 0x55 */
	uint8_t  magic2; /* 0xaa */
} GCC_ATTRIBUTE(packed);

struct direntry {
	uint8_t entryname[11];
	uint8_t attrib;
	uint8_t NTRes;
	uint8_t milliSecondStamp;
	uint16_t crtTime;
	uint16_t crtDate;
	uint16_t accessDate;
	uint16_t hiFirstClust;
	uint16_t modTime;
	uint16_t modDate;
	uint16_t loFirstClust;
	uint32_t entrysize;
} GCC_ATTRIBUTE(packed);

struct partTable {
	uint8_t booter[446];
	struct {
		uint8_t bootflag;
		uint8_t beginchs[3];
		uint8_t parttype;
		uint8_t endchs[3];
		uint32_t absSectStart;
		uint32_t partSize;
	} pentry[4];
	uint8_t  magic1; /* 0x55 */
	uint8_t  magic2; /* 0xaa */
} GCC_ATTRIBUTE(packed);

#ifdef _MSC_VER
#pragma pack ()
#endif

// Must be constructed with a shared_ptr or it will throw an exception on internal call to shared_from_this()
class fatDrive final : public DOS_Drive, public std::enable_shared_from_this<fatDrive> {
public:
	fatDrive(const char* sysFilename, uint32_t bytesector,
	         uint32_t cylsector, uint32_t headscyl, uint32_t cylinders,
	         uint8_t mediaid, bool roflag);
	fatDrive(const fatDrive&)            = delete; // prevent copying
	fatDrive& operator=(const fatDrive&) = delete; // prevent assignment
	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst = false) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, const FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* _bytes_sector, uint8_t* _sectors_cluster,
	                    uint16_t* _total_clusters,
	                    uint16_t* _free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte(void) override;
	bool IsReadOnly() const override { return readonly; }
	bool IsRemote(void) override;
	bool IsRemovable(void) override;
	Bits UnMount(void) override;
	void EmptyCache(void) override {}
	bool SetVolumeLabel(const std::string& name) override;
	bool DeleteVolumeLabel() override;
	std::optional<uint32_t> GetSerial() override;
	std::string LabelOnMedium() override;

public:
	uint8_t readSector(uint32_t sectnum, void * data);
	uint8_t writeSector(uint32_t sectnum, void * data);
	uint32_t getAbsoluteSectFromBytePos(uint32_t startClustNum, uint32_t bytePos);
	uint32_t getSectorCount();
	uint32_t getSectorSize(void);
	uint32_t getClusterSize(void);
	uint32_t getAbsoluteSectFromChain(uint32_t startClustNum, uint32_t logicalSector);
	bool allocateCluster(uint32_t useCluster, uint32_t prevCluster);
	uint32_t appendCluster(uint32_t startCluster);
	void deleteClustChain(uint32_t startCluster, uint32_t bytePos);
	uint32_t getFirstFreeClust(void);
	bool directoryBrowse(uint32_t dirClustNumber, direntry *useEntry, int32_t entNum, int32_t start=0);
	bool directoryChange(uint32_t dirClustNumber, direntry *useEntry, int32_t entNum);
	std::shared_ptr<imageDisk> loadedDisk;
	bool created_successfully;
	uint32_t partSectOff;

private:
	uint32_t getClusterValue(uint32_t clustNum);
	void setClusterValue(uint32_t clustNum, uint32_t clustValue);
	uint32_t getClustFirstSect(uint32_t clustNum);
	bool FindNextInternal(uint32_t dirClustNumber, DOS_DTA & dta, direntry *foundEntry);
	bool getDirClustNum(const char * dir, uint32_t * clustNum, bool parDir);
	bool getFileDirEntry(const char* const filename, direntry* useEntry,
	                     uint32_t* dirClust, uint32_t* subEntry,
	                     const bool dir_ok = false);
	bool addDirectoryEntry(uint32_t dirClustNumber, direntry useEntry);
	std::optional<int32_t> FindRootLabelIndex();
	void zeroOutCluster(uint32_t clustNumber);
	bool getEntryName(const char *fullname, char *entname);

	uint8_t mediaid;
	bootstrap bootbuffer;
	bool absolute;
	bool readonly;
	uint8_t fattype;
	uint32_t CountOfClusters;
	uint32_t firstDataSector;
	uint32_t firstRootDirSect;

	uint32_t cwdDirCluster;

	uint8_t fatSectBuffer[1024];
	uint32_t curFatSect;
};

class cdromDrive final : public localDrive
{
public:
	cdromDrive(const char _driveLetter, const char* startdir,
	           uint16_t _bytes_sector, uint8_t _sectors_cluster,
	           uint16_t _total_clusters, uint16_t _free_clusters,
	           uint8_t _mediaid, int& error);
	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst = false) override;
	void SetDir(const char* path) override;
	bool IsRemote(void) override;
	bool IsRemovable(void) override;
	Bits UnMount(void) override;
	bool SetVolumeLabel(const std::string&) override
	{
		return false;
	}
	bool DeleteVolumeLabel() override
	{
		return false;
	}

private:
	uint8_t subUnit;
	char driveLetter;
};

#ifdef _MSC_VER
#pragma pack (1)
#endif
struct isoPVD {
	uint8_t type;
	uint8_t standardIdent[5];
	uint8_t version;
	uint8_t unused1;
	uint8_t systemIdent[32];
	uint8_t volumeIdent[32];
	uint8_t unused2[8];
	uint32_t volumeSpaceSizeL;
	uint32_t volumeSpaceSizeM;
	uint8_t unused3[32];
	uint16_t volumeSetSizeL;
	uint16_t volumeSetSizeM;
	uint16_t volumeSeqNumberL;
	uint16_t volumeSeqNumberM;
	uint16_t logicBlockSizeL;
	uint16_t logicBlockSizeM;
	uint32_t pathTableSizeL;
	uint32_t pathTableSizeM;
	uint32_t locationPathTableL;
	uint32_t locationOptPathTableL;
	uint32_t locationPathTableM;
	uint32_t locationOptPathTableM;
	uint8_t rootEntry[34];
	uint32_t unused4[1858];
} GCC_ATTRIBUTE(packed);

struct isoDirEntry {
	uint8_t length;
	uint8_t extAttrLength;
	uint32_t extentLocationL;
	uint32_t extentLocationM;
	uint32_t dataLengthL;
	uint32_t dataLengthM;
	uint8_t dateYear;
	uint8_t dateMonth;
	uint8_t dateDay;
	uint8_t timeHour;
	uint8_t timeMin;
	uint8_t timeSec;
	uint8_t timeZone;
	uint8_t fileFlags;
	uint8_t fileUnitSize;
	uint8_t interleaveGapSize;
	uint16_t VolumeSeqNumberL;
	uint16_t VolumeSeqNumberM;
	uint8_t fileIdentLength;
	uint8_t ident[222];
} GCC_ATTRIBUTE(packed);

#ifdef _MSC_VER
#pragma pack ()
#endif

#define EXTENT_LOCATION(de)	((de).extentLocationL)
#define DATA_LENGTH(de)		((de).dataLengthL)

#define ISO_FRAMESIZE		2048
#define ISO_ASSOCIATED		4
#define ISO_DIRECTORY		2
#define ISO_HIDDEN		1
#define ISO_MAX_FILENAME_LENGTH 37
#define ISO_MAXPATHNAME		256
#define ISO_FIRST_VD		16
#define IS_ASSOC(fileFlags)	(!!(fileFlags & ISO_ASSOCIATED))
#define IS_DIR(fileFlags)	(!!(fileFlags & ISO_DIRECTORY))
#define IS_HIDDEN(fileFlags)	(!!(fileFlags & ISO_HIDDEN))
#define ISO_MAX_HASH_TABLE_SIZE 	100

// Must be constructed with a shared_ptr or it will throw an exception on internal call to shared_from_this()
class isoDrive final : public DOS_Drive, public std::enable_shared_from_this<isoDrive> {
public:
	isoDrive(char driveLetter, const char* device_name, uint8_t mediaid,
	         int& error);
	~isoDrive() override = default;
	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, const FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* bytes_sector, uint8_t* sectors_cluster,
	                    uint16_t* total_clusters,
	                    uint16_t* free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte(void) override;
	void EmptyCache(void) override {}
	bool IsReadOnly() const override { return true; }
	bool IsRemote(void) override;
	bool IsRemovable(void) override;
	Bits UnMount(void) override;
	bool readSector(uint8_t* buffer, uint32_t sector);
	// A file's extent and size by its DOS path; nothing for a directory or a
	// miss (ada-deu0).
	std::optional<std::pair<uint32_t, uint32_t>> FileExtent(const char* name);
	const char* ImagePath() const
	{
		return fileName;
	}
	// The member path MOUNT read the image from when ImagePath is its
	// cache copy (`game.isz/game.iso`); empty for an image on the host.
	const std::string& SourceChain() const
	{
		return source_chain;
	}
	void SetSourceChain(const std::string& chain)
	{
		source_chain = chain;
	}
	const char* GetLabel() override
	{
		return discLabel;
	}
	bool SetVolumeLabel(const std::string&) override
	{
		return false;
	}
	bool DeleteVolumeLabel() override
	{
		return false;
	}
	void Activate(void) override;

private:
	int  readDirEntry(isoDirEntry *de, uint8_t *data);
	bool loadImage();
	bool lookupSingle(isoDirEntry *de, const char *name, uint32_t sectorStart, uint32_t length);
	bool lookup(isoDirEntry *de, const char *path);
	int  UpdateMscdex(char driveLetter, const char* physicalPath, uint8_t& subUnit);
	int  GetDirIterator(const isoDirEntry* de);
	bool GetNextDirEntry(const int dirIterator, isoDirEntry* de);
	void FreeDirIterator(const int dirIterator);
	bool ReadCachedSector(uint8_t** buffer, const uint32_t sector);
	
	struct DirIterator {
		bool valid;
		bool root;
		uint32_t currentSector;
		uint32_t endSector;
		uint32_t pos;
	} dirIterators[MAX_OPENDIRS];
	
	int nextFreeDirIterator;
	
	struct SectorHashEntry {
		bool valid;
		uint32_t sector;
		uint8_t data[ISO_FRAMESIZE];
	} sectorHashEntries[ISO_MAX_HASH_TABLE_SIZE];

	bool iso;
	bool dataCD;
	isoDirEntry rootEntry;
	uint8_t mediaid;
	char fileName[CROSS_LEN];
	std::string source_chain = {};
	uint8_t subUnit;
	char driveLetter;
	char discLabel[32];
};

// The archive after the mount (archive mount design D16): anything but
// Ready answers DOS error 21 until a reconnect confirms the archive.
enum class ArchiveMountState { Ready, Changed, Lost, Disconnected };

// A read-only drive over an indexed archive (archive mount design,
// Phase 2). The source is the in-process reader in tests and the
// helper client in the engine; members come from memory or the cache.
class ArchiveDrive final : public DOS_Drive,
                           public std::enable_shared_from_this<ArchiveDrive> {
public:
	// Anything the source reads through and must outlive it: the chain
	// links of an entered or nested archive (a window's parent, a cache
	// copy's lease). Opaque here so this header stays free of the helper.
	struct HeldResources {
		virtual ~HeldResources() = default;
	};
	// What a reopen hands back: the fresh source and what it reads
	// through, which replaces the drive's held resources after the source.
	struct Reopened {
		std::unique_ptr<ArchiveMount::ArchiveSource> source = {};
		std::shared_ptr<HeldResources> held                 = {};
	};
	struct ReconnectSpec {
		// A new source on the same path, or a null source with the detail set.
		std::function<Reopened(std::string* detail)> reopen = {};
		int64_t backoff_seconds      = 5;
		std::function<int64_t()> now = {}; // unix seconds; empty: the
		                                   // system clock
	};
	// What MOUNT -freesize or -size sets, as for a directory mount.
	struct MountGeometry {
		uint16_t bytes_sector   = 512;
		uint8_t sectors_cluster = 32;
		uint16_t total_clusters = 0;
		uint16_t free_clusters  = 0;
	};
	struct Options {
		// D14: archive_memory_limit, below which a member is inflated
		// into memory on open; and what the drive keeps of those.
		int64_t memory_limit_bytes  = 16ll * 1024 * 1024;
		int64_t memory_retain_bytes = 64ll * 1024 * 1024;
		// D16: how the drive reopens its archive; MOUNT fills reopen
		// with the helper client on the validated path.
		std::optional<ReconnectSpec> reconnect = {};
		// Removed with the drive, after its source: MOUNT's scratch for
		// the helper client's in-memory materializations, and the lock
		// that keeps Cleanup away from it.
		std::filesystem::path owned_scratch_dir = {};
		std::shared_ptr<ArchiveMount::FileLock> scratch_lock = {};
		// Released after the source, by the drive.
		std::shared_ptr<HeldResources> held = {};
		// The archive MOUNT was given when it entered a house archive's
		// inner one by itself (UTF-8); empty otherwise.
		std::string entered_from = {};
		// Reported by the drive and by a union over it in place of
		// their own numbers.
		std::optional<MountGeometry> geometry = {};
	};
	struct CreateResult {
		enum class Failure {
			None,
			RootNotFound,
			TreeInvalid,
			CacheNeeded,
			CacheFailed
		};
		std::shared_ptr<ArchiveDrive> drive = {};
		std::string error                   = {};
		Failure failure                     = Failure::None;
	};
	// root_dos_path per D10 ("" for the whole archive); the label is
	// folded to FAT form; info_text is what MOUNT shows. A sequential
	// source needs a lease (its one pass runs here); null means no cache.
	static CreateResult Create(
	        std::unique_ptr<ArchiveMount::ArchiveSource> source,
	        std::unique_ptr<ArchiveMount::ArchiveCache::Lease> lease,
	        std::string_view root_dos_path, std::string_view label,
	        std::string_view info_text, const Options& options);
	~ArchiveDrive() override;

	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* dir, DOS_DTA& dta, bool fcb_findfirst) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* bytes_sector, uint8_t* sectors_cluster,
	                    uint16_t* total_clusters,
	                    uint16_t* free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte() override;
	void EmptyCache() override {}
	bool IsReadOnly() const override
	{
		return true;
	}
	bool IsRemote() override;
	bool IsRemovable() override;
	Bits UnMount() override;
	const char* GetLabel() override;
	bool SetVolumeLabel(const std::string& name) override;
	bool DeleteVolumeLabel() override;

	// The search without a DTA: dir and pattern as DOS hands them to
	// FindFirst ("" is the root; the pattern is NAME.EXT with wildcards,
	// padded or not). False with the DOS error set when dir is missing.
	struct Listing {
		std::string name       = {};
		uint32_t size          = 0;
		uint16_t date          = 0;
		uint16_t time          = 0;
		FatAttributeFlags attr = {};
	};
	bool List(const char* dir, const char* pattern, FatAttributeFlags search_attr,
	          bool fcb_findfirst, std::vector<Listing>& out);

	struct Allocation {
		uint16_t bytes_sector   = 512;
		uint8_t sectors_cluster = 1;
		uint16_t total_clusters = 0;
	};
	// The smallest power-of-two cluster that fits total_bytes into
	// 65535 clusters; the declared total is reported as used, nothing free.
	static Allocation ComputeAllocation(int64_t total_bytes);
	// Uppercase, [A-Z0-9_-] kept and anything else '_', at most 11
	// bytes; "ARCHIVE" for an empty label.
	static std::string FoldLabel(std::string_view label);

	ArchiveMountState State() const;
	// Ready now, after one reconnect attempt when the backoff allows.
	bool IsReady() override;
	static const char* StateName(ArchiveMountState state);
	// One reconnect now, backoff or not; true when the drive is Ready after
	// it.
	bool Reconnect(std::string* detail);

	const ArchiveMount::ArchiveSource& Source() const;
	const ArchiveMount::ArchiveTree& Tree() const;
	// The archive with the chain to the drive's level, as MOUNT names it.
	const std::string& SourcePath() const;
	const std::string& EnteredFrom() const;
	const std::optional<MountGeometry>& Geometry() const;
	int64_t RetainedMemoryBytes() const;

private:
	ArchiveDrive();
	struct Impl;
	std::unique_ptr<Impl> impl;
};

// The sidecar union (archive mount design D3, D4, 3.1, 3.2): a read-only
// lower drive under a localDrive over the sidecar. Reads fall through,
// writes copy up, deletes and renames of lower entries go into the record.
class UnionDrive final : public DOS_Drive,
                         public std::enable_shared_from_this<UnionDrive> {
public:
	// sidecar_dir must exist; without a record there, one starts from the
	// archive's identity. The lower is typed because RemoveDir lists it
	// without a guest DTA (ArchiveDrive::List).
	static std::shared_ptr<UnionDrive> Create(std::shared_ptr<ArchiveDrive> lower,
	                                          const std::filesystem::path& sidecar_dir,
	                                          char drive_letter,
	                                          const ArchiveMount::SidecarRecord& identity,
	                                          std::string* error);
	~UnionDrive() override;

	struct Allocation {
		uint16_t bytes_sector   = 512;
		uint8_t sectors_cluster = 32;
		uint16_t total_clusters = 32765;
		uint16_t free_clusters  = 0;
	};
	// The geometry MOUNT -freesize gives a directory, for the bytes free
	// on the disk under the sidecar: 16 KiB clusters, at most 65534 free.
	static Allocation AllocationForFreeBytes(uintmax_t free_bytes);

	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* dir, DOS_DTA& dta, bool fcb_findfirst) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* bytes_sector, uint8_t* sectors_cluster,
	                    uint16_t* total_clusters, uint16_t* free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte() override;
	void EmptyCache() override;
	bool IsReadOnly() const override
	{
		return false;
	}
	bool IsRemote() override;
	bool IsRemovable() override;
	Bits UnMount() override;
	bool IsReady() override;

	// Moves with every operation that may give a lower file a sidecar
	// copy; an open handle on a lower file looks again only then.
	uint64_t SidecarGeneration() const;
	bool InSidecar(const char* name);
	// The sidecar's host file for a DOS name, "" when it is not there.
	std::string HostPathOf(const char* name);
	const char* GetLabel() override;
	bool SetVolumeLabel(const std::string& name) override;
	bool DeleteVolumeLabel() override;

	// Writes the record now when it is dirty. Also runs two seconds
	// after the last change and at unmount.
	bool Flush(std::string* error);
	// Every live union's Flush, for quit_func, and the last: after it a
	// union writes and logs nothing.
	static void FlushAtExit();
	static int LiveUnions();

	const ArchiveMount::SidecarRecord& Record() const;
	const std::filesystem::path& SidecarDirectory() const;
	std::shared_ptr<DOS_Drive> Lower() const;

	// A lower file into the sidecar under the same or another DOS name,
	// date kept, read-only cleared; parents_made gets the directories it
	// created, shallowest first, so a caller can undo them.
	bool CopyUp(const char* lower_name, const char* upper_name,
	            std::vector<std::string>* parents_made = nullptr);

private:
	UnionDrive();
	struct Impl;
	std::unique_ptr<Impl> impl;
};

// The archive drive behind a mount: the drive itself, or the lower
// drive of a sidecar union; null for anything else.
std::shared_ptr<ArchiveDrive> ArchiveDriveOf(const std::shared_ptr<DOS_Drive>& drive);

// UnMount's answer while a DOS file on the drive is open: its handles
// hold the archive, the cache lease and the sidecar's record.
constexpr Bits UnmountRefusedOpenFiles = 3;

// Whether any open DOS file belongs to the drive in its slot.
bool DriveHasOpenFiles(const DOS_Drive* drive);

class VFILE_Block;
using vfile_block_t = std::shared_ptr<VFILE_Block>;

class Virtual_Drive final : public DOS_Drive {
public:
	Virtual_Drive();
	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FileUnlink(const char* name) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;
	bool TestDir(const char* dir) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst) override;
	bool FindNext(DOS_DTA& dta) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, const FatAttributeFlags attr) override;
	bool Rename(const char* oldname, const char* newname) override;
	bool AllocationInfo(uint16_t* _bytes_sector, uint8_t* _sectors_cluster,
	                    uint16_t* _total_clusters,
	                    uint16_t* _free_clusters) override;
	bool FileExists(const char* name) override;
	uint8_t GetMediaByte() override;
	void EmptyCache() override;
	bool IsReadOnly() const override { return true; }
	bool IsRemote() override;
	bool IsRemovable() override;
	Bits UnMount() override;
	const char* GetLabel() override;
	bool SetVolumeLabel(const std::string&) override
	{
		return false;
	}
	bool DeleteVolumeLabel() override
	{
		return false;
	}

private:
	Virtual_Drive(const Virtual_Drive&); // prevent copying
	Virtual_Drive& operator= (const Virtual_Drive&); // prevent assignment
	vfile_block_t search_file;
	bool is_name_equal(vfile_block_t file_block, const char* name) const;
	vfile_block_t find_vfile_by_name(const char* name) const;
	vfile_block_t find_vfile_dir_by_name(const char* dir) const;
	bool vfile_name_exists(const std::string& name) const;
};

// Must be constructed with a shared_ptr as it uses weak_from_this()
// std::enable_shared_from_this inherited from localDrive
class Overlay_Drive final : public localDrive {
public:
	Overlay_Drive(const char *startdir,
	              const char *overlay,
	              uint16_t _bytes_sector,
	              uint8_t _sectors_cluster,
	              uint16_t _total_clusters,
	              uint16_t _free_clusters,
	              uint8_t _mediaid,
	              uint8_t &error);

	std::unique_ptr<DOS_File> FileOpen(const char* name, uint8_t flags) override;
	std::unique_ptr<DOS_File> FileCreate(const char* name,
	                                     FatAttributeFlags attributes) override;
	bool FindFirst(const char* _dir, DOS_DTA& dta, bool fcb_findfirst) override;
	bool FindNext(DOS_DTA& dta) override;
	bool FileUnlink(const char* name) override;
	bool GetFileAttr(const char* name, FatAttributeFlags* attr) override;
	bool SetFileAttr(const char* name, const FatAttributeFlags attr) override;
	bool FileExists(const char* name) override;
	bool Rename(const char* oldname, const char* newname) override;
	void EmptyCache(void) override;

	std::pair<NativeFileHandle, std::string> create_file_in_overlay(
	        const char* dos_filename, const FatAttributeFlags attributes);

	Bits UnMount(void) override;
	bool TestDir(const char* dir) override;
	bool RemoveDir(const char* dir) override;
	bool MakeDir(const char* dir) override;

private:
	char overlaydir[CROSS_LEN];
	// The overlay folder's own name for dos_name lies in a hidden path.
	bool OverlayHides(const char* dos_name) const;
	bool Sync_leading_dirs(const char* dos_filename);
	void add_DOSname_to_cache(const char* name);
	void remove_DOSname_from_cache(const char* name);
	void add_DOSdir_to_cache(const char* name);
	void remove_DOSdir_from_cache(const char* name);
	void update_cache(bool read_directory_contents = false);

	std::vector<std::string> deleted_files_in_base; //Set is probably better, or some other solution (involving the disk).
	std::vector<std::string> deleted_paths_in_base; //Currently only used to hide the overlay folder.
	std::string overlap_folder;
	void add_deleted_file(const char* name, bool create_on_disk);
	void remove_deleted_file(const char* name, bool create_on_disk);
	bool is_deleted_file(const char* name);
	void add_deleted_path(const char* name, bool create_on_disk);
	void remove_deleted_path(const char* name, bool create_on_disk);
	bool is_deleted_path(const char* name);
	bool check_if_leading_is_deleted(const char* name);

	bool is_dir_only_in_overlay(const char* name); //cached


	void remove_special_file_from_disk(const char* dosname, const char* operation);
	void add_special_file_to_disk(const char* dosname, const char* operation);
	std::string create_filename_of_special_operation(const char* dosname, const char* operation);
	void convert_overlay_to_DOSname_in_base(char* dirname );
	//For caching the update_cache routine.
	std::vector<std::string> DOSnames_cache; //Also set is probably better.
	std::vector<std::string> DOSdirs_cache; //Can not blindly change its type. it is important that subdirs come after the parent directory.
	const std::string special_prefix;
};

#pragma GCC diagnostic pop

void DRIVES_Init();

#endif // DOSBOX_DRIVES_H
