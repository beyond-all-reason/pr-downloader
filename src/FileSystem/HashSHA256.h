/* This file is part of pr-downloader (GPL v2 or later), see the LICENSE file */

#pragma once

#include "IHash.h"

#include <Sha256.h>

class HashSHA256 : public IHash
{
public:
	void Init() override;
	void Final() override;
	void Update(const char* data, const int size) override;
	bool Set(const unsigned char* data, int size) override;
	unsigned char get(int pos) const override;

	int getSize() const override
	{
		return SHA256_DIGEST_SIZE;
	}

	std::string toString() const override
	{
		return IHash::toString(&digest[0], SHA256_DIGEST_SIZE);
	}

private:
	CSha256 context = {};
	unsigned char digest[SHA256_DIGEST_SIZE] = {};
};
