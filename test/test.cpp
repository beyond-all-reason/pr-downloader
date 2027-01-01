#include <cstddef>
#include <cstdio>
#include <unordered_map>
#define BOOST_TEST_MODULE Float3
#include <algorithm>
#include <base64.h>
#include <boost/test/unit_test.hpp>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <random>
#include <string>

#include "Downloader/Http/IOThreadPool.h"
#include "FileSystem/FileSystem.h"
#include "FileSystem/HashGzip.h"
#include "FileSystem/HashMD5.h"
#include "FileSystem/HashSHA256.h"
#include "FileSystem/SevenZipArchive.h"
#include "Util.h"

BOOST_AUTO_TEST_CASE(EscapeFilenameTest)
{
	BOOST_CHECK("_____" == CFileSystem::EscapeFilename("/<|>/"));
	BOOST_CHECK("_____" == CFileSystem::EscapeFilename("/<|>\\"));
	BOOST_CHECK("abC123" == CFileSystem::EscapeFilename("abC123"));
}

BOOST_AUTO_TEST_CASE(HashGzipTest)
{
	// Uncompressed output is:
	//   b'a'*100000 + b'cnoi1au4enfygw7oem9xbm3xoMBV9wmXOwuodawdca'
	constexpr int input_size = 178 + 10;
	unsigned char input[input_size] = {
		31, 139, 8, 0, 176, 70, 139, 98, 2, 255, 237, 193, 61, 14, 69, 64, 24, 0, 192, 51, 9, 137,
		104, 245, 162, 19, 237, 231, 231, 189, 40, 214, 86, 178, 220, 222, 53, 20, 51, 19, 1, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 124, 213, 122, 230, 163, 138, 171, 217, 207, 223, 243, 47, 109, 222, 83, 119, 47, 169,
		190, 243, 208, 79, 93, 73, 243, 88, 174, 188, 69, 217, 214, 120, 1, 52, 234, 240, 146, 202,
		134, 1, 0,
		// We add and allow some additional data past stream end as it's
		// supposed to be ignored by zlib.
		23, 12, 43, 12, 41, 0, 0, 4, 2, 4};
	std::string input_hash = "9a3b049769e61efaced3b73adb6fc43e";

	HashMD5 md5_hash;
	BOOST_CHECK(md5_hash.IHash::Set(input_hash));

	HashGzip gzip_hash(std::make_unique<HashMD5>());
	gzip_hash.Init();
	for (int i = 0; i < input_size; ++i) {
		gzip_hash.Update(reinterpret_cast<char*>(&input[i]), 1);
	}
	gzip_hash.Final();
	BOOST_CHECK(gzip_hash.compare(&md5_hash));

	// When we corrupt input, we expect FFFF... hash.
	input[100] = 20;
	input[101] = 13;
	gzip_hash.Init();
	gzip_hash.Update(reinterpret_cast<char*>(input), input_size);
	gzip_hash.Final();
	BOOST_CHECK(gzip_hash.get(0) == 255);
}

static std::string sha256Of(const std::string& input)
{
	HashSHA256 hash;
	hash.Init();
	hash.Update(input.data(), static_cast<int>(input.size()));
	hash.Final();
	return hash.toString();
}

BOOST_AUTO_TEST_CASE(HashSHA256Test)
{
	// NIST FIPS 180-2 test vectors.
	BOOST_CHECK_EQUAL(sha256Of(""),
	                  "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
	BOOST_CHECK_EQUAL(sha256Of("abc"),
	                  "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
	BOOST_CHECK_EQUAL(sha256Of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
	                  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

	HashSHA256 million;
	million.Init();
	const std::string chunk(1000, 'a');
	for (int i = 0; i < 1000; ++i) {
		million.Update(chunk.data(), static_cast<int>(chunk.size()));
	}
	million.Final();
	BOOST_CHECK_EQUAL(million.toString(),
	                  "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");

	HashSHA256 expected;
	BOOST_CHECK(expected.IHash::Set(
		std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")));
	HashSHA256 computed;
	computed.Init();
	computed.Update("abc", 3);
	computed.Final();
	BOOST_CHECK(expected.compare(&computed));
}

BOOST_AUTO_TEST_CASE(IOThreadPoolTest)
{
	constexpr int handlersCount = 1000;
	constexpr int accCount = 1000;
	constexpr int modRetEval = 3;
	std::vector<int> counters(handlersCount);
	std::vector<int> queue(handlersCount * accCount);
	int total_ret_counter = 0;
	for (int h = 0; h < handlersCount; ++h) {
		for (int c = 0; c < accCount; ++c) {
			queue[h * accCount + c] = h;
		}
	}

	std::default_random_engine gen(std::random_device{}());
	std::shuffle(queue.begin(), queue.end(), gen);

	IOThreadPool pool(8, 10);
	std::vector<IOThreadPool::Handle> handlers;
	handlers.reserve(handlersCount);
	for (int i = 0; i < handlersCount; ++i) {
		handlers.emplace_back(pool.getHandle());
	}
	for (size_t i = 0; i < queue.size(); ++i) {
		int val = queue[i];
		handlers[val].submit(
			[&counters, &total_ret_counter, val, modRetEval]() -> IOThreadPool::OptRetF {
				counters[val] += 1;
				if (val % modRetEval == 0) {
					return [&total_ret_counter]() { total_ret_counter += 1; };
				}
				return std::nullopt;
			});
		if (i % handlersCount) {
			pool.pullResults();
		}
	}
	pool.finish();
	constexpr int expexted_total_ret_countet =
		accCount * ((handlersCount + modRetEval - 1) / modRetEval);
	BOOST_CHECK(total_ret_counter == expexted_total_ret_countet);
	for (int i = 0; i < handlersCount; ++i) {
		;
		BOOST_CHECK(counters[i] == accCount);
	}
}

BOOST_AUTO_TEST_CASE(ParseArgumentsTest)
{
	using ArgsT = std::unordered_map<std::string, std::vector<std::string>>;
	using PosT = std::vector<std::string>;
	const std::unordered_map<std::string, bool> opts = {
		{"opt1", true},
		{"opt2", true},
		{"flag1", false},
		{"flag2", false},
	};

	// Correct usage
	{
		constexpr int argc = 13;
		const char* argv[argc] = {"prd",     "--opt1", "value",   "pos1",   "--opt2=value=asd=asd",
		                          "--flag1", "pos2",   "--flag2", "--opt1", "--value2",
		                          "--opt2",  "value2", "--flag1"};
		const auto [args, positional] = parseArguments(argc, const_cast<char**>(argv), opts);
		const ArgsT expected_args = {
			{"opt1", {"value", "--value2"}},
			{"opt2", {"value=asd=asd", "value2"}},
			{"flag1", {}},
			{"flag2", {}},
		};
		const PosT expected_positional = {"pos1", "pos2"};
		BOOST_CHECK(args == expected_args);
		BOOST_CHECK(positional == expected_positional);
	}

	// Invalid option
	{
		constexpr int argc = 3;
		const char* argv[argc] = {"prd", "--opt_unknown", "asd"};
		BOOST_CHECK_THROW(parseArguments(argc, const_cast<char**>(argv), opts), ArgumentParseEx);
	}

	// Taking value when it shouldn't
	{
		constexpr int argc = 2;
		const char* argv[argc] = {"prd", "--flag1=asdasd"};
		BOOST_CHECK_THROW(parseArguments(argc, const_cast<char**>(argv), opts), ArgumentParseEx);
	}

	// No value for option
	{
		constexpr int argc = 2;
		const char* argv[argc] = {"prd", "--opt1"};
		BOOST_CHECK_THROW(parseArguments(argc, const_cast<char**>(argv), opts), ArgumentParseEx);
	}
}

static void writeBase64File(const std::filesystem::path& path, const std::string& content)
{
	const std::string data = base64_decode(content);
	std::ofstream out(path, std::ios::binary);
	out.write(data.data(), data.size());
}

BOOST_AUTO_TEST_CASE(SevenZipArchiveTest)
{
	namespace fs = std::filesystem;

	const fs::path tmpDir = fs::temp_directory_path() / "prd_7z_test";
	std::error_code ec;
	fs::remove_all(tmpDir, ec);
	fs::create_directories(tmpDir);
	struct Cleanup {
		fs::path dir;
		~Cleanup()
		{
			std::error_code ignore;
			fs::remove_all(dir, ignore);
		}
	} cleanup{tmpDir};

	// Non-existent archive must not crash on construction/destruction.
	{
		CSevenZipArchive missing((tmpDir / "does_not_exist.7z").string());
		BOOST_CHECK_EQUAL(missing.NumFiles(), 0u);
		std::vector<unsigned char> buf;
		BOOST_CHECK(!missing.GetFile(0, buf));
	}

	// Corrupt archive must not crash or leak on construction/destruction.
	{
		const fs::path corruptPath = tmpDir / "corrupt.7z";
		std::ofstream out(corruptPath, std::ios::binary);
		out << "not a valid 7z archive";
		out.close();

		CSevenZipArchive corrupt(corruptPath.string());
		BOOST_CHECK_EQUAL(corrupt.NumFiles(), 0u);
	}

	// Valid LZMA2 solid 7z archive containing "hello.txt" ("hello 7zip") and "sub/nested.txt"
	// ("nested").
	const fs::path samplePath = tmpDir / "sample.7z";
	writeBase64File(
		samplePath,
		"N3q8ryccAAQgJWA2igAAAAAAAAAhAAAAAAAAAGn9kMsBAA9oZWxsbyA3emlwbmVzdGVkAAAAgTMHrg/PObAMB8hD"
		"f0Gx+v3i+3npbT0Rfid2+sfLGwngxBCkh3WF25fe520WRatZVQ/nGF/gQ/WXqGorniFVxJ2hBVb5+Eu6pPtiQDV/"
		"seoVoMVd9xwGY+BxeHQRioWJyE28oUoHbriw3Y7Vt34+8yAAAAAXBhQBCXYABwsBAAEjAwEBBV0AEAAADICaCgH/"
		"JeTTAAA=");

	{
		CSevenZipArchive archive(samplePath.string());
		BOOST_REQUIRE_EQUAL(archive.NumFiles(), 2u);

		std::unordered_map<std::string, std::string> extracted;
		for (unsigned int i = 0; i < archive.NumFiles(); ++i) {
			std::string name;
			int size = 0;
			int mode = 0;
			archive.FileInfo(i, name, size, mode);
			std::vector<unsigned char> data;
			BOOST_REQUIRE(archive.GetFile(i, data));
			BOOST_CHECK_EQUAL(static_cast<int>(data.size()), size);
			extracted[name] = std::string(data.begin(), data.end());
		}
		BOOST_CHECK_EQUAL(extracted["hello.txt"], "hello 7zip");
		BOOST_CHECK_EQUAL(extracted["sub/nested.txt"], "nested");
	}

	// Test CFileSystem::extract on valid 7z archive.
	const fs::path extractDir = tmpDir / "out";
	BOOST_REQUIRE(fileSystem->extract(samplePath.string(), extractDir.string(), true));
	{
		std::ifstream in(extractDir / "hello.txt", std::ios::binary);
		std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		BOOST_CHECK_EQUAL(content, "hello 7zip");
	}
	{
		std::ifstream in(extractDir / "sub" / "nested.txt", std::ios::binary);
		std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		BOOST_CHECK_EQUAL(content, "nested");
	}

	// 7z archive with path traversal entry "../evil.txt" must be rejected by extract().
	const fs::path travPath = tmpDir / "trav.7z";
	writeBase64File(
		travPath,
		"N3q8ryccAAQ7eDHoBAAAAAAAAAB2AAAAAAAAAL6UCfxub3BlAQQGAAEJBAAHCwEAAQEADAQACAoBED/RqwAABQIO"
		"AYAZCwAAAAAAAAAAAAAAER8ALgAuAAAALgAuAC8AZQB2AGkAbAAuAHQAeAB0AAAAGQQAAAAAFBIBADcJO4Lji90B"
		"+hw8guOL3QEVCgEAEIDtQSCApIEAAA==");
	const fs::path travDst = tmpDir / "trav_out";
	fs::create_directories(travDst);
	BOOST_CHECK(!fileSystem->extract(travPath.string(), travDst.string(), true));
	BOOST_CHECK(!fs::exists(tmpDir / "evil.txt"));

	// Zip archive with "C:x.txt" and "dir/a:b.txt": on Windows ':' must be replaced in all path
	// components, so that it's not treated as a drive letter or an alternate data stream.
	const fs::path colonPath = tmpDir / "colon.zip";
	writeBase64File(
		colonPath,
		"UEsDBBQAAAAAAAAAIVy379yDAQAAAAEAAAAHAAAAQzp4LnR4dDFQSwMEFAAAAAAAAAAhXA2+1RoBAAAAAQAAAAsA"
		"AABkaXIvYTpiLnR4dDJQSwECFAMUAAAAAAAAACFct+/cgwEAAAABAAAABwAAAAAAAAAAAAAApAEAAAAAQzp4LnR4"
		"dFBLAQIUAxQAAAAAAAAAIVwNvtUaAQAAAAEAAAALAAAAAAAAAAAAAACkASYAAABkaXIvYTpiLnR4dFBLBQYAAAAA"
		"AgACAG4AAABQAAAAAAA=");
	const fs::path colonDst = tmpDir / "colon_out";
	BOOST_REQUIRE(fileSystem->extract(colonPath.string(), colonDst.string(), true));
#ifdef _WIN32
	BOOST_CHECK(fs::exists(colonDst / "C_x.txt"));
	BOOST_CHECK(fs::exists(colonDst / "dir" / "a_b.txt"));
#else
	BOOST_CHECK(fs::exists(colonDst / "C:x.txt"));
	BOOST_CHECK(fs::exists(colonDst / "dir" / "a:b.txt"));
#endif
}

BOOST_AUTO_TEST_CASE(MalformedZipArchiveTest)
{
	namespace fs = std::filesystem;

	const fs::path tmpDir = fs::temp_directory_path() / "prd_zip_test";
	std::error_code ec;
	fs::remove_all(tmpDir, ec);
	fs::create_directories(tmpDir);
	struct Cleanup {
		fs::path dir;
		~Cleanup()
		{
			std::error_code ignore;
			fs::remove_all(dir, ignore);
		}
	} cleanup{tmpDir};

	const auto extract = [&](const std::string& name, const std::string& content) {
		const fs::path path = tmpDir / (name + ".zip");
		writeBase64File(path, content);
		return fileSystem->extract(path.string(), (tmpDir / name).string(), true);
	};

	// Zip with a.txt, b.txt, c.txt where central directory entry of b.txt has invalid signature.
	// Must fail instead of extracting only a.txt.
	BOOST_CHECK(!extract(
		"bad_signature",
		"UEsDBBQAAAAAAAAAIQAtcwfwAwAAAAMAAAAFAAAAYS50eHRhYWFQSwMEFAAAAAAAAAAhAA3PZUADAAAAAwAAAAUA"
		"AABiLnR4dGJiYlBLAwQUAAAAAAAAACEA7aS7LwMAAAADAAAABQAAAGMudHh0Y2NjUEsBAhQDFAAAAAAAAAAhAC1z"
		"B/ADAAAAAwAAAAUAAAAAAAAAAAAAAKSBAAAAAGEudHh0UEsAABQDFAAAAAAAAAAhAA3PZUADAAAAAwAAAAUAAAAA"
		"AAAAAAAAAKSBJgAAAGIudHh0UEsBAhQDFAAAAAAAAAAhAO2kuy8DAAAAAwAAAAUAAAAAAAAAAAAAAKSBTAAAAGMu"
		"dHh0UEsFBgAAAAADAAMAmQAAAHIAAAAAAA=="));
	BOOST_CHECK(!fs::exists(tmpDir / "bad_signature" / "a.txt"));

	// Same files, but b.txt has a stray byte in the extra field. Whether it's accepted depends on
	// the minizip version, but success must mean that all the files were extracted.
	const bool badExtraExtracted = extract(
		"bad_extra",
		"UEsDBBQAAAAAAAAAIQAtcwfwAwAAAAMAAAAFAAAAYS50eHRhYWFQSwMEFAAAAAAAAAAhAA3PZUADAAAAAwAAAAUA"
		"AABiLnR4dGJiYlBLAwQUAAAAAAAAACEA7aS7LwMAAAADAAAABQAAAGMudHh0Y2NjUEsBAhQDFAAAAAAAAAAhAC1z"
		"B/ADAAAAAwAAAAUAAAAAAAAAAAAAAKSBAAAAAGEudHh0UEsBAhQDFAAAAAAAAAAhAA3PZUADAAAAAwAAAAUAAQAA"
		"AAAAAAAAAKSBJgAAAGIudHh0AFBLAQIUAxQAAAAAAAAAIQDtpLsvAwAAAAMAAAAFAAAAAAAAAAAAAACkgUwAAABj"
		"LnR4dFBLBQYAAAAAAwADAJoAAAByAAAAAAA=");
	if (badExtraExtracted) {
		BOOST_CHECK(fs::exists(tmpDir / "bad_extra" / "a.txt"));
		BOOST_CHECK(fs::exists(tmpDir / "bad_extra" / "b.txt"));
		BOOST_CHECK(fs::exists(tmpDir / "bad_extra" / "c.txt"));
	}

	// ZIP64 end of central directory claiming 2^60 entries must not abort on allocation.
	BOOST_CHECK(!extract(
		"bad_count",
		"UEsGBiwAAAAAAAAALQAtAAAAAAAAAAAAAAAAAAAAABAAAAAAAAAAEAAAAAAAAAAAAAAAAAAAAABQSwYHAAAAAAAA"
		"AAAAAAAAAQAAAFBLBQYAAAAA////////////////AAA="));
}
