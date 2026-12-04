// ===========================================================================
// [SERVER] MarkManager.cpp
// Guild Mark Manager - Server Side
// Handles: mark allocation, index persistence, symbol storage, block sync
// ===========================================================================
#include "stdafx.h"
#include <Core/Logging.hpp>
#include "MarkManager.h"
#include <Core/server_config.h>

#include "crc32.h"

#include <fmt/format.h>
#include <fstream>
#include <sstream>

#include <cstdio>
#include <algorithm>

#ifdef _WIN32
#include <direct.h>
#endif

// ---------------------------------------------------------------------------
// [SERVER] Construction / Destruction
// ---------------------------------------------------------------------------
namespace fs = std::filesystem;
namespace {
bool Publish(const fs::path& temporary, const fs::path& target) {
#ifdef _WIN32
    return MoveFileExW(temporary.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    std::error_code error; fs::rename(temporary, target, error); return !error;
#endif
}
}

CGuildMarkManager::CGuildMarkManager(fs::path directory)
    : m_directory(directory.empty() ? auriga::config::GuildDirectory() : std::move(directory)), m_pathPrefix("mark")
{
    fs::create_directories(m_directory);
    const uint32_t totalMarks = MAX_IMAGE_COUNT * CGuildMarkImage::MARK_TOTAL_COUNT;
    for (uint32_t i = 0; i < totalMarks; ++i) m_setFreeMarkID.insert(i);
}

class CGuildMarkManager::StorageGuard {
    CGuildMarkManager& owner;
    std::unique_lock<std::recursive_mutex> local;
public:
    explicit StorageGuard(CGuildMarkManager& value) : owner(value), local(value.m_storageMutex) {
        if (owner.m_storageDepth++) return;
        try {
            owner.m_storageLock = std::make_unique<auriga::ProcessFileLock>(owner.m_directory / ".storage.lock");
            owner.RefreshStorage();
        } catch (...) {
            --owner.m_storageDepth; owner.m_storageLock.reset(); throw;
        }
    }
    ~StorageGuard() { if (!--owner.m_storageDepth) owner.m_storageLock.reset(); }
};

std::string CGuildMarkManager::StorageStamp() const {
    std::string stamp;
    std::vector<fs::path> paths{m_directory / (m_pathPrefix + "_index"), m_directory / "guild_symbol.tga"};
    for (unsigned i = 0; i < MAX_IMAGE_COUNT; ++i) paths.push_back(m_directory / fmt::format("{}_{}.tga", m_pathPrefix, i));
    for (const auto& path : paths) {
        if (!fs::exists(path)) { stamp += "missing;"; continue; }
        stamp += fmt::format("{}:{};", fs::file_size(path), fs::last_write_time(path).time_since_epoch().count());
    }
    return stamp;
}

void CGuildMarkManager::RefreshStorage() {
    const auto stamp = StorageStamp();
    if (stamp == m_storageStamp) return;
    m_storageStamp.clear();
    m_mapIdx_Image.clear(); m_mapGID_MarkID.clear(); m_mapSymbol.clear(); m_setFreeMarkID.clear();
    for (uint32_t i = 0; i < MAX_IMAGE_COUNT * CGuildMarkImage::MARK_TOTAL_COUNT; ++i) m_setFreeMarkID.insert(i);
    const auto index = m_directory / (m_pathPrefix + "_index");
    if (fs::exists(index) && !LoadMarkIndex()) throw std::runtime_error("Invalid shared guild mark index");
    if (!LoadSymbol((m_directory / "guild_symbol.tga").string().c_str())) throw std::runtime_error("Invalid shared guild symbols");
    m_storageStamp = StorageStamp();
}

CGuildMarkManager::~CGuildMarkManager()
{
	m_mapIdx_Image.clear();
}

// ---------------------------------------------------------------------------
// [SERVER] Path management
// ---------------------------------------------------------------------------
bool CGuildMarkManager::GetMarkImageFilename(uint32_t imgIdx, std::string& path) const
{
	if (imgIdx >= MAX_IMAGE_COUNT)
		return false;

	path = (m_directory / fmt::format("{}_{}.tga", m_pathPrefix, imgIdx)).string();
	return true;
}

void CGuildMarkManager::SetMarkPathPrefix(const char* prefix)
{
	m_pathPrefix = prefix;
    m_storageStamp.clear();
}

// ---------------------------------------------------------------------------
// [SERVER] Index persistence - server owns the mark index file
// ---------------------------------------------------------------------------
bool CGuildMarkManager::LoadMarkIndex()
{
    StorageGuard storage(*this);
	const std::string path = (m_directory / (m_pathPrefix + "_index")).string();

	std::ifstream file(path);

	if (!file)
		return false;

	m_mapGID_MarkID.clear(); m_setFreeMarkID.clear();
    for (uint32_t i = 0; i < MAX_IMAGE_COUNT * CGuildMarkImage::MARK_TOTAL_COUNT; ++i) m_setFreeMarkID.insert(i);
	std::string line;

	while (std::getline(file, line))
	{
		std::istringstream ins(line);

		uint32_t guildID = 0, markID = 0;

		if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        if (!(ins >> guildID >> markID) || !AddMarkIDByGuildID(guildID, markID)) return false;
	}

	LoadMarkImages();
	return true;
}

bool CGuildMarkManager::SaveMarkIndex()
{
    StorageGuard storage(*this);
	const std::string path = (m_directory / (m_pathPrefix + "_index")).string();

	const auto temporary = path + ".new";
	std::ofstream file(temporary);

	if (!file)
	{
		LOG_ERROR("MarkManager::SaveMarkIndex: cannot open index file {}", path);
		return false;
	}

	for (const auto& [guildID, markID] : m_mapGID_MarkID)
		file << fmt::format("{} {}\n", guildID, markID);

	file.flush(); const bool written = bool(file); file.close();
    m_storageStamp.clear();
    return written && Publish(temporary, path);
}

// ---------------------------------------------------------------------------
// [SERVER] Image loading
// ---------------------------------------------------------------------------
void CGuildMarkManager::LoadMarkImages()
{
    StorageGuard storage(*this);
	bool isMarkExists[MAX_IMAGE_COUNT]{};

	for (const auto& [guildID, markID] : m_mapGID_MarkID)
	{
		if (markID < MAX_IMAGE_COUNT * CGuildMarkImage::MARK_TOTAL_COUNT)
			isMarkExists[markID / CGuildMarkImage::MARK_TOTAL_COUNT] = true;
	}

	for (uint32_t i = 0; i < MAX_IMAGE_COUNT; ++i)
	{
        std::string path;
        if (isMarkExists[i] && (!GetMarkImageFilename(i, path) || !fs::exists(path) || !__GetImage(i)))
            throw std::runtime_error("Cannot load shared guild mark atlas");
	}
}

bool CGuildMarkManager::SaveMarkImage(uint32_t imgIdx)
{
    StorageGuard storage(*this);
    std::string path;
    if (!GetMarkImageFilename(imgIdx, path)) return false;
    auto* image = __GetImage(imgIdx);
    m_storageStamp.clear();
    return image && image->Save((path + ".new").c_str()) && Publish(path + ".new", path);
}

// ---------------------------------------------------------------------------
// [SERVER] __GetImage - load or create image on demand
// ---------------------------------------------------------------------------
CGuildMarkImage* CGuildMarkManager::__GetImage(uint32_t imgIdx)
{
	auto it = m_mapIdx_Image.find(imgIdx);
	if (it != m_mapIdx_Image.end())
		return it->second.get();

	std::string imagePath;
	if (!GetMarkImageFilename(imgIdx, imagePath))
		return nullptr;

	auto pkImage = std::make_unique<CGuildMarkImage>();

	if (!pkImage->Load(imagePath.c_str()))
	{
		if (fs::exists(imagePath) || !pkImage->Build((imagePath + ".new").c_str()) || !Publish(imagePath + ".new", imagePath) || !pkImage->Load(imagePath.c_str()))
		{
			LOG_ERROR("MarkManager::__GetImage: failed to create/load image {} ({})", imgIdx, imagePath.c_str());
			return nullptr;
		}
	}

	CGuildMarkImage* rawPtr = pkImage.get();
	m_mapIdx_Image.emplace(imgIdx, std::move(pkImage));
	return rawPtr;
}

// ---------------------------------------------------------------------------
// [SERVER] Mark ID management
// ---------------------------------------------------------------------------
bool CGuildMarkManager::AddMarkIDByGuildID(uint32_t guildID, uint32_t markID)
{
	if (markID >= MAX_IMAGE_COUNT * CGuildMarkImage::MARK_TOTAL_COUNT)
		return false;

	if (!m_setFreeMarkID.count(markID) || !m_mapGID_MarkID.emplace(guildID, markID).second) return false;
	m_setFreeMarkID.erase(markID);
	return true;
}

uint32_t CGuildMarkManager::GetMarkID(uint32_t guildID)
{
    StorageGuard storage(*this);
	auto it = m_mapGID_MarkID.find(guildID);
	if (it == m_mapGID_MarkID.end())
		return INVALID_MARK_ID;
	return it->second;
}

// ---------------------------------------------------------------------------
// [SERVER] __AllocMarkID - allocate a new mark slot for a guild
// ---------------------------------------------------------------------------
uint32_t CGuildMarkManager::__AllocMarkID(uint32_t guildID)
{
	auto it = m_setFreeMarkID.begin();
	if (it == m_setFreeMarkID.end())
		return INVALID_MARK_ID;

	const uint32_t markID = *it;
	const uint32_t imgIdx = markID / CGuildMarkImage::MARK_TOTAL_COUNT;

	CGuildMarkImage* pkImage = __GetImage(imgIdx);
	if (pkImage && AddMarkIDByGuildID(guildID, markID))
		return markID;

	return INVALID_MARK_ID;
}

uint32_t CGuildMarkManager::GetMarkImageCount()
{
    StorageGuard storage(*this);
	return static_cast<uint32_t>(m_mapIdx_Image.size());
}

uint32_t CGuildMarkManager::GetMarkCount()
{
    StorageGuard storage(*this);
	return static_cast<uint32_t>(m_mapGID_MarkID.size());
}

// ---------------------------------------------------------------------------
// [SERVER] CopyMarkIdx - serialize mark index to network buffer
// ---------------------------------------------------------------------------
void CGuildMarkManager::CopyMarkIdx(char* pcBuf, size_t bufSize)
{
    StorageGuard storage(*this);
	const size_t requiredSize = m_mapGID_MarkID.size() * sizeof(uint16_t) * 2;

	if (bufSize < requiredSize)
	{
		LOG_ERROR("MarkManager::CopyMarkIdx: buffer too small ({} < {})", bufSize, requiredSize);
		return;
	}

	uint16_t* pwBuf = reinterpret_cast<uint16_t*>(pcBuf);

	for (const auto& [guildID, markID] : m_mapGID_MarkID)
	{
		if (guildID > 0xFFFF || markID > 0xFFFF)
		{
			LOG_ERROR("MarkManager::CopyMarkIdx: value overflow (guildID={}, markID={})", guildID, markID);
			continue;
		}

		*(pwBuf++) = static_cast<uint16_t>(guildID);
		*(pwBuf++) = static_cast<uint16_t>(markID);
	}
}

// ---------------------------------------------------------------------------
// [SERVER] SaveMark - save a guild's mark image data
// ---------------------------------------------------------------------------
uint32_t CGuildMarkManager::SaveMark(uint32_t guildID, uint8_t* pbMarkImage)
{
    StorageGuard storage(*this);
	uint32_t idMark = GetMarkID(guildID);

	if (idMark == INVALID_MARK_ID)
	{
		idMark = __AllocMarkID(guildID);
		if (idMark == INVALID_MARK_ID)
		{
			LOG_ERROR("MarkManager::SaveMark: cannot alloc mark for guild {}", guildID);
			return INVALID_MARK_ID;
		}
		LOG_INFO("MarkManager::SaveMark: allocated mark {} for guild {}", idMark, guildID);
	}
	else
	{
		LOG_INFO("MarkManager::SaveMark: found existing mark {} for guild {}", idMark, guildID);
	}

	const uint32_t imgIdx = idMark / CGuildMarkImage::MARK_TOTAL_COUNT;
	CGuildMarkImage* pkImage = __GetImage(imgIdx);

	if (pkImage)
	{
		pkImage->SaveMark(idMark % CGuildMarkImage::MARK_TOTAL_COUNT, pbMarkImage);
		if (!SaveMarkImage(imgIdx) || !SaveMarkIndex()) return INVALID_MARK_ID;
	}

	return pkImage ? idMark : INVALID_MARK_ID;
}

// ---------------------------------------------------------------------------
// [SERVER] DeleteMark - remove a guild's mark
// ---------------------------------------------------------------------------
void CGuildMarkManager::DeleteMark(uint32_t guildID)
{
    StorageGuard storage(*this);
	auto it = m_mapGID_MarkID.find(guildID);
	if (it == m_mapGID_MarkID.end())
		return;

	const uint32_t markID = it->second;

	CGuildMarkImage* pkImage = __GetImage(markID / CGuildMarkImage::MARK_TOTAL_COUNT);
	if (!pkImage || !pkImage->DeleteMark(markID % CGuildMarkImage::MARK_TOTAL_COUNT) ||
        !SaveMarkImage(markID / CGuildMarkImage::MARK_TOTAL_COUNT)) return;

	m_mapGID_MarkID.erase(it);
	m_setFreeMarkID.insert(markID);

	SaveMarkIndex();
}

// ---------------------------------------------------------------------------
// [SERVER] GetDiffBlocks - find blocks that differ from client's CRC list
// ---------------------------------------------------------------------------
void CGuildMarkManager::GetDiffBlocks(uint32_t imgIdx, const uint32_t* crcList,
                                       std::map<uint8_t, const SGuildMarkBlock*>& mapDiffBlocks)
{
    StorageGuard storage(*this);
	mapDiffBlocks.clear();

	if (m_mapIdx_Image.find(imgIdx) == m_mapIdx_Image.end())
	{
		LOG_ERROR("MarkManager::GetDiffBlocks: invalid image index {}", imgIdx);
		return;
	}

	CGuildMarkImage* p = __GetImage(imgIdx);
	if (p)
		p->GetDiffBlocks(crcList, mapDiffBlocks);
}

// ---------------------------------------------------------------------------
// [SERVER] GetBlockCRCList - get CRC list for an image (used in sync protocol)
// ---------------------------------------------------------------------------
bool CGuildMarkManager::GetBlockCRCList(uint32_t imgIdx, uint32_t* crcList)
{
    StorageGuard storage(*this);
	if (m_mapIdx_Image.find(imgIdx) == m_mapIdx_Image.end())
	{
		LOG_ERROR("MarkManager::GetBlockCRCList: invalid image index {}", imgIdx);
		return false;
	}

	CGuildMarkImage* p = __GetImage(imgIdx);
	if (p)
		p->GetBlockCRCList(crcList);

	return true;
}

// ---------------------------------------------------------------------------
// [SERVER] Symbol management - server stores guild symbols
// ---------------------------------------------------------------------------
const CGuildMarkManager::TGuildSymbol* CGuildMarkManager::GetGuildSymbol(uint32_t guildID)
{
    StorageGuard storage(*this);
	auto it = m_mapSymbol.find(guildID);
	if (it == m_mapSymbol.end())
		return nullptr;
	return &it->second;
}

bool CGuildMarkManager::LoadSymbol(const char* filename)
{
    StorageGuard storage(*this);
	std::ifstream file(filename, std::ios::binary);

	if (!file)
		return true;

	m_mapSymbol.clear();
	uint32_t symbolCount = 0;

	if (!file.read(reinterpret_cast<char*>(&symbolCount), sizeof(symbolCount)))
	{
		LOG_ERROR("MarkManager::LoadSymbol: failed to read symbol count from {}", filename);
		return false;
	}

	if (symbolCount > 100000)
	{
		LOG_ERROR("MarkManager::LoadSymbol: suspicious symbol count {} in {}", symbolCount, filename);
		return false;
	}

	for (uint32_t i = 0; i < symbolCount; ++i)
	{
		uint32_t guildID = 0;
		uint32_t dwSize = 0;

		if (!file.read(reinterpret_cast<char*>(&guildID), sizeof(guildID)) ||
		    !file.read(reinterpret_cast<char*>(&dwSize), sizeof(dwSize)))
		{
			LOG_ERROR("MarkManager::LoadSymbol: truncated file at entry {}/{}", i, symbolCount);
			return false;
		}

		if (dwSize > MAX_SYMBOL_SIZE)
		{
			LOG_ERROR("MarkManager::LoadSymbol: symbol {} too large ({} > {}), skipping", guildID, dwSize, MAX_SYMBOL_SIZE);
			return false;
		}

		TGuildSymbol gs;
		gs.raw.resize(dwSize);

		if (!file.read(reinterpret_cast<char*>(gs.raw.data()), dwSize))
		{
			LOG_ERROR("MarkManager::LoadSymbol: incomplete read for guild {}", guildID);
			return false;
		}

		gs.crc = GetCRC32(reinterpret_cast<const char*>(gs.raw.data()), dwSize);
		if (!m_mapSymbol.emplace(guildID, std::move(gs)).second) return false;
	}

	return true;
}

bool CGuildMarkManager::SaveSymbol(const char* filename)
{
    StorageGuard storage(*this);
	const std::string temporary = std::string(filename) + ".new";
	std::ofstream file(temporary, std::ios::binary);

	if (!file)
	{
		LOG_ERROR("MarkManager::SaveSymbol: cannot open {} for writing", filename);
		return false;
	}

	const uint32_t symbolCount = static_cast<uint32_t>(m_mapSymbol.size());
	file.write(reinterpret_cast<const char*>(&symbolCount), sizeof(symbolCount));

	for (const auto& [guildID, symbol] : m_mapSymbol)
	{
		const uint32_t id = guildID;
		const uint32_t dwSize = static_cast<uint32_t>(symbol.raw.size());

		file.write(reinterpret_cast<const char*>(&id), sizeof(id));
		file.write(reinterpret_cast<const char*>(&dwSize), sizeof(dwSize));

		if (!symbol.raw.empty())
			file.write(reinterpret_cast<const char*>(symbol.raw.data()), dwSize);
	}
    file.flush(); const bool written = bool(file); file.close();
    m_storageStamp.clear();
    return written && Publish(temporary, filename);
}

// ---------------------------------------------------------------------------
// [SERVER] UploadSymbol - receive symbol data from client
// ---------------------------------------------------------------------------
bool CGuildMarkManager::UploadSymbol(uint32_t guildID, int iSize, const uint8_t* pbyData)
{
    StorageGuard storage(*this);
	if (iSize < 0)
	{
		LOG_ERROR("MarkManager::UploadSymbol: negative size {} for guild {}", iSize, guildID);
		return false;
	}

    if (static_cast<uint32_t>(iSize) > MAX_SYMBOL_SIZE || (iSize > 0 && !pbyData))
	{
		LOG_ERROR("MarkManager::UploadSymbol: size {} exceeds limit {} for guild {}", iSize, MAX_SYMBOL_SIZE, guildID);
		return false;
	}

	LOG_INFO("MarkManager::UploadSymbol: guild={} size={}", guildID, iSize);

	auto [it, inserted] = m_mapSymbol.try_emplace(guildID, TGuildSymbol{});
	TGuildSymbol& rSymbol = it->second;
	rSymbol.raw.clear();

	if (iSize > 0 && pbyData)
	{
		rSymbol.raw.assign(pbyData, pbyData + iSize);
		rSymbol.crc = GetCRC32(reinterpret_cast<const char*>(pbyData), iSize);
	}
    return SaveSymbol((m_directory / "guild_symbol.tga").string().c_str());
}

std::vector<char> CGuildMarkManager::MarkIndexSnapshot() {
    StorageGuard storage(*this);
    std::vector<char> result(m_mapGID_MarkID.size() * sizeof(uint16_t) * 2);
    CopyMarkIdx(result.data(), result.size());
    return result;
}
