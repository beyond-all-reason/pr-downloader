/* This file is part of pr-downloader (GPL v2 or later), see the LICENSE file */

#include "HashSHA256.h"

#include <assert.h>

void HashSHA256::Init()
{
	isset = false;
	Sha256_Init(&context);
}

void HashSHA256::Update(const char* data, const int size)
{
	Sha256_Update(&context, reinterpret_cast<const Byte*>(data), size);
}

void HashSHA256::Final()
{
	isset = true;
	Sha256_Final(&context, digest);
}

unsigned char HashSHA256::get(int pos) const
{
	assert(pos < SHA256_DIGEST_SIZE);
	return digest[pos];
}

bool HashSHA256::Set(const unsigned char* data, int size)
{
	if (size != getSize())
		return false;
	for (int i = 0; i < size; i++)
		digest[i] = data[i];
	isset = true;
	return true;
}
