/* This file is part of the Spring engine (GPL v2 or later), see LICENSE.html */

#include "ZipArchive.h"

#include <algorithm>
#include <stdexcept>

#include "Logger.h"

CZipArchive::CZipArchive(const std::string& archiveName)
	: IArchive(archiveName)
{
	zip = unzOpen(archiveName.c_str());
	if (!zip) {
		LOG_ERROR("Error opening %s", archiveName.c_str());
		return;
	}

	// number_entry comes straight from the archive, don't trust it for allocations.
	unz_global_info64 globalZipInfo{};
	if (unzGetGlobalInfo64(zip, &globalZipInfo) != UNZ_OK) {
		LOG_ERROR("Error reading %s", archiveName.c_str());
		return;
	}
	ZPOS64_T entriesRead = 0;

	// We need to map file positions to speed up opening later
	for (int ret = unzGoToFirstFile(zip); ret == UNZ_OK; ret = unzGoToNextFile(zip)) {
		unz_file_info info;
		char fName[512];

		if (unzGetCurrentFileInfo(zip, &info, fName, sizeof(fName), nullptr, 0, nullptr, 0) !=
		    UNZ_OK) {
			break;
		}
		++entriesRead;
		fName[sizeof(fName) - 1] = '\0';

		const std::string fLowerName = fName;
		if (fLowerName.empty()) {
			continue;
		}
		const char last = fLowerName[fLowerName.length() - 1];
		if ((last == '/') || (last == '\\')) {
			continue;  // exclude directory names
		}

		FileData fd;
		if (unzGetFilePos(zip, &fd.fp) != UNZ_OK) {
			continue;
		}
		fd.size = info.uncompressed_size;
		fd.origName = fName;
		fd.crc = info.crc;
		fd.mode = 0755;
		if (info.external_fa > 0) {
			fd.mode = info.external_fa >> 16;
		}
		fileData.push_back(std::move(fd));
		//		lcNameIndex[fLowerName] = fileData.size() - 1;
	}

	// Iteration stops at the first malformed entry. Reject the whole archive then, so it's not
	// silently extracted only partially. This compares counts instead of checking for
	// UNZ_END_OF_LIST_OF_FILE because minizip doesn't return it for archives with 0 or 65535 files.
	if (entriesRead < globalZipInfo.number_entry) {
		LOG_ERROR("Malformed archive %s: read only %llu of %llu entries", archiveName.c_str(),
		          static_cast<unsigned long long>(entriesRead),
		          static_cast<unsigned long long>(globalZipInfo.number_entry));
		fileData.clear();
	}
}

CZipArchive::~CZipArchive()
{
	if (zip) {
		unzClose(zip);
	}
}

bool CZipArchive::IsOpen() const
{
	return zip != nullptr;
}

unsigned int CZipArchive::NumFiles() const
{
	return fileData.size();
}

void CZipArchive::FileInfo(unsigned int fid, std::string& name, int& size, int& mode) const
{
	//	assert(IsFileId(fid));

	name = fileData[fid].origName;
	size = fileData[fid].size;
	mode = fileData[fid].mode;
}

unsigned int CZipArchive::GetCrc32(unsigned int fid)
{
	//	assert(IsFileId(fid));

	return fileData[fid].crc;
}

// To simplify things, files are always read completely into memory from
// the zip-file, since zlib does not provide any way of reading more
// than one file at a time
bool CZipArchive::GetFile(unsigned int fid, std::vector<unsigned char>& buffer)
{
	// Prevent opening files on missing/invalid archives
	if (!zip || fid >= fileData.size()) {
		return false;
	}
	//	assert(IsFileId(fid));

	if (unzGoToFilePos(zip, &fileData[fid].fp) != UNZ_OK) {
		return false;
	}

	unz_file_info fi;
	if (unzGetCurrentFileInfo(zip, &fi, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK) {
		return false;
	}

	if (unzOpenCurrentFile(zip) != UNZ_OK) {
		return false;
	}

	buffer.resize(fi.uncompressed_size);

	bool ret = true;
	if (!buffer.empty() &&
	    unzReadCurrentFile(zip, buffer.data(), buffer.size()) != static_cast<int>(buffer.size())) {
		ret = false;
	}

	if (unzCloseCurrentFile(zip) == UNZ_CRCERROR) {
		ret = false;
	}

	if (!ret) {
		buffer.clear();
	}

	return ret;
}
