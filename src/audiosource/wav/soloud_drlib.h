/*
SoLoud audio engine - allocation callbacks for dr_wav, dr_flac and dr_mp3
Copyright (c) 2027 William Horvath

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

#ifndef SOLOUD_DRLIB_H
#define SOLOUD_DRLIB_H

#include <stdlib.h>

namespace SoLoud
{

// The dr_* libraries don't tell why something failed, so make them allocate through these, which set aOutOfMemory if they can't. It has to outlive
// the decoder. Callbacks is the library's type for them, which is the same in all of them but for the name.
template <typename Callbacks>
Callbacks drlibAllocationCallbacks(bool &aOutOfMemory)
{
	auto check = [](void *aData, void *aUserData) {
		if (!aData)
			*static_cast<bool *>(aUserData) = true;
		return aData;
	};
	static constexpr auto checked = check;
	return {
	    .pUserData = &aOutOfMemory,
	    .onMalloc = [](size_t aSize, void *aUserData) { return checked(malloc(aSize), aUserData); },
	    .onRealloc = [](void *aData, size_t aSize, void *aUserData) { return checked(realloc(aData, aSize), aUserData); },
	    .onFree = [](void *aData, void * /*aUserData*/) { free(aData); },
	};
}

} // namespace SoLoud

#endif
