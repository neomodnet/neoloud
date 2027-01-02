/*
SoLoud audio engine - stand-in for the C++ runtime library
Copyright (c) 2013-2020 Jari Komppa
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

// The parts of the C++ runtime library (libstdc++ or libc++) which SoLoud needs at link time, for C programs that link to the static
// library without it. This is a library of its own (soloud_nocxx), because programs which contain C++ code must get the real ones.
//
// It's in C, with the functions under their mangled names, so that it doesn't depend on how a standard library declares them. CMake builds
// it with hidden visibility: otherwise shared C++ libraries in the same program would use these instead of the real ones, too.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

// so that these don't clash with the real ones if something else in the program links them statically
#define WEAK __attribute__((weak))

__attribute__((noreturn)) static void fail(const char *aReason)
{
	fprintf(stderr, "SoLoud: %s\n", aReason);
	abort();
}

// memory

static void *tryAllocate(size_t aSize)
{
	return malloc(aSize ? aSize : 1);
}

static void *allocate(size_t aSize)
{
	void *data = tryAllocate(aSize);
	if (!data)
		fail("out of memory");
	return data;
}

// On top of malloc, because the functions for this differ between platforms and some have none. What malloc returned is stored right in
// front of the aligned memory.
static void *tryAllocateAligned(size_t aSize, size_t aAlignment)
{
	const size_t alignment = aAlignment < sizeof(void *) ? sizeof(void *) : aAlignment;
	const size_t overhead = sizeof(void *) + alignment - 1;
	void *data = aSize <= SIZE_MAX - overhead ? malloc(aSize + overhead) : NULL;
	if (!data)
		return NULL;
	void **aligned = (void **)(((uintptr_t)data + overhead) & ~(uintptr_t)(alignment - 1));
	aligned[-1] = data;
	return aligned;
}

static void *allocateAligned(size_t aSize, size_t aAlignment)
{
	void *data = tryAllocateAligned(aSize, aAlignment);
	if (!data)
		fail("out of memory");
	return data;
}

static void freeAligned(void *aData)
{
	if (aData)
		free(((void **)aData)[-1]);
}

// operator delete and delete[], without and with an alignment
WEAK void _ZdlPv(void *aData)
{
	free(aData);
}
WEAK void _ZdaPv(void *aData)
{
	free(aData);
}
WEAK void _ZdlPvSt11align_val_t(void *aData, size_t aAlignment)
{
	(void)aAlignment;
	freeAligned(aData);
}
WEAK void _ZdaPvSt11align_val_t(void *aData, size_t aAlignment)
{
	(void)aAlignment;
	freeAligned(aData);
}

// std::nothrow, an empty object which only selects the operators below that take one
WEAK const char _ZSt7nothrow = 0;

// operator new and new[], without and with std::nothrow, and the operator delete and delete[] that take a size. Their names contain the type behind size_t.
#define SIZED_OPERATORS(SIZE_TYPE) \
	WEAK void *_Znw##SIZE_TYPE(size_t aSize) \
	{ \
		return allocate(aSize); \
	} \
	WEAK void *_Zna##SIZE_TYPE(size_t aSize) \
	{ \
		return allocate(aSize); \
	} \
	WEAK void *_Znw##SIZE_TYPE##St11align_val_t(size_t aSize, size_t aAlignment) \
	{ \
		return allocateAligned(aSize, aAlignment); \
	} \
	WEAK void *_Zna##SIZE_TYPE##St11align_val_t(size_t aSize, size_t aAlignment) \
	{ \
		return allocateAligned(aSize, aAlignment); \
	} \
	WEAK void *_Znw##SIZE_TYPE##RKSt9nothrow_t(size_t aSize, const void *aNothrow) \
	{ \
		(void)aNothrow; \
		return tryAllocate(aSize); \
	} \
	WEAK void *_Zna##SIZE_TYPE##RKSt9nothrow_t(size_t aSize, const void *aNothrow) \
	{ \
		(void)aNothrow; \
		return tryAllocate(aSize); \
	} \
	WEAK void *_Znw##SIZE_TYPE##St11align_val_tRKSt9nothrow_t(size_t aSize, size_t aAlignment, const void *aNothrow) \
	{ \
		(void)aNothrow; \
		return tryAllocateAligned(aSize, aAlignment); \
	} \
	WEAK void *_Zna##SIZE_TYPE##St11align_val_tRKSt9nothrow_t(size_t aSize, size_t aAlignment, const void *aNothrow) \
	{ \
		(void)aNothrow; \
		return tryAllocateAligned(aSize, aAlignment); \
	} \
	WEAK void _ZdlPv##SIZE_TYPE(void *aData, size_t aSize) \
	{ \
		(void)aSize; \
		free(aData); \
	} \
	WEAK void _ZdaPv##SIZE_TYPE(void *aData, size_t aSize) \
	{ \
		(void)aSize; \
		free(aData); \
	} \
	WEAK void _ZdlPv##SIZE_TYPE##St11align_val_t(void *aData, size_t aSize, size_t aAlignment) \
	{ \
		(void)aSize; \
		(void)aAlignment; \
		freeAligned(aData); \
	} \
	WEAK void _ZdaPv##SIZE_TYPE##St11align_val_t(void *aData, size_t aSize, size_t aAlignment) \
	{ \
		(void)aSize; \
		(void)aAlignment; \
		freeAligned(aData); \
	}

SIZED_OPERATORS(j) // unsigned int
SIZED_OPERATORS(m) // unsigned long
SIZED_OPERATORS(y) // unsigned long long

// compiler support

WEAK void __cxa_pure_virtual(void)
{
	fail("pure virtual function called");
}

// Guards of function-local statics. The compiler only defines the meaning of the first byte (nonzero once initialized), the second one
// is ours. Nothing that SoLoud initializes this way takes long, so waiting threads can spin.
WEAK int __cxa_guard_acquire(unsigned char *aGuard)
{
	while (1)
	{
		if (__atomic_load_n(&aGuard[0], __ATOMIC_ACQUIRE))
			return 0;
		if (!__atomic_exchange_n(&aGuard[1], 1, __ATOMIC_ACQUIRE))
		{
			// may have been initialized between the two checks
			if (!__atomic_load_n(&aGuard[0], __ATOMIC_ACQUIRE))
				return 1;
			__atomic_store_n(&aGuard[1], 0, __ATOMIC_RELEASE);
			return 0;
		}
	}
}

WEAK void __cxa_guard_release(unsigned char *aGuard)
{
	__atomic_store_n(&aGuard[0], 1, __ATOMIC_RELEASE);
	__atomic_store_n(&aGuard[1], 0, __ATOMIC_RELEASE);
}

// The vtables of the classes' type info, which is next to each of the library's own vtables. Only dynamic_cast, typeid and exceptions look
// at it, and SoLoud uses none of them, so all that's needed is an address: type info points behind the first two entries.
#define TYPE_INFO_VTABLE_ENTRIES 3
WEAK void *_ZTVN10__cxxabiv117__class_type_infoE[TYPE_INFO_VTABLE_ENTRIES] = {NULL};
WEAK void *_ZTVN10__cxxabiv120__si_class_type_infoE[TYPE_INFO_VTABLE_ENTRIES] = {NULL};
WEAK void *_ZTVN10__cxxabiv121__vmi_class_type_infoE[TYPE_INFO_VTABLE_ENTRIES] = {NULL};

// error paths of the inlined standard library code: libstdc++

// std::__throw_bad_alloc()
WEAK void _ZSt17__throw_bad_allocv(void)
{
	fail("out of memory");
}

// std::__throw_bad_array_new_length()
WEAK void _ZSt28__throw_bad_array_new_lengthv(void)
{
	fail("bad array length");
}

// std::__throw_length_error(const char *)
WEAK void _ZSt20__throw_length_errorPKc(const char *aReason)
{
	fail(aReason);
}

// std::__glibcxx_assert_fail(const char *, int, const char *, const char *), used in unoptimized builds
WEAK void _ZSt21__glibcxx_assert_failPKciS0_S0_(const char *aFile, int aLine, const char *aFunction, const char *aCondition)
{
	(void)aFile;
	(void)aLine;
	(void)aFunction;
	fail(aCondition);
}

// libc++

// std::__1::__libcpp_verbose_abort(const char *, ...)
WEAK void _ZNSt3__122__libcpp_verbose_abortEPKcz(const char *aFormat, ...)
{
	fail(aFormat);
}
