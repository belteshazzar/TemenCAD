/*
 * Force-included into every Manifold source (CMakeLists.txt): Manifold's Vec, which holds a solid's
 * vertices, half-edges and the rest of its mesh, allocates with bare malloc/free and, in a release
 * build, does not check for NULL (its ASSERT is compiled out), so running out of memory wrote through
 * a null pointer: a crash natively, silent corruption under wasm, where address 0 is ordinary memory.
 * Routed here, an allocation is counted against the build's memory limit and a refusal throws
 * std::bad_alloc, which the guard around every geometry call turns into a clean build error (guard.cpp).
 *
 * Every standard header Manifold uses is included first, so the library's own declarations of malloc and
 * free (some headers repeat them: musl's sched.h, reached through <mutex>) are read before the names are
 * replaced. The replacements have C linkage, like what they replace, so a header that repeats a plain
 * declaration later still agrees with them; one that declared them otherwise would be a compile error,
 * never a silent change.
 */
#ifndef TEMEN_MANIFOLD_ALLOC_H
#define TEMEN_MANIFOLD_ALLOC_H
#ifdef __cplusplus
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <stdint.h>
#include <stdlib.h>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <vector>
extern "C" void *temen_geometry_alloc(std::size_t n);
extern "C" void temen_geometry_free(void *p);
#define malloc(n) temen_geometry_alloc(n)
#define free(p) temen_geometry_free(p)
#endif
#endif
