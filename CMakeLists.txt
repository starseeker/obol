cmake_minimum_required(VERSION 3.16)

# Modern CMake project definition with metadata
project(Obol
  VERSION 2.0.0
  DESCRIPTION "A 3D visualization library implementing a subset of the Open Inventor 2.1 API (with some variations)"
  HOMEPAGE_URL "https://github.com/starseeker/obol"
  LANGUAGES C CXX
  )

# Set modern CMake policies
cmake_policy(SET CMP0054 NEW)  # Only interpret if() arguments as variables or keywords when unquoted
cmake_policy(SET CMP0072 NEW)  # FindOpenGL prefers GLVND
cmake_policy(SET CMP0075 NEW)  # Include CMAKE_REQUIRED_LIBRARIES in CheckIncludeFile
cmake_policy(SET CMP0077 NEW)  # option() honors normal variables
cmake_policy(SET CMP0079 NEW)  # target_link_libraries() allows use with targets in other directories
if(POLICY CMP0118)
  cmake_policy(SET CMP0118 NEW)  # GENERATED property is globally visible (needed for build-dir parser files)
endif()

# Project variables for compatibility
set(OBOL_MAJOR_VERSION ${PROJECT_VERSION_MAJOR})
set(OBOL_MINOR_VERSION ${PROJECT_VERSION_MINOR})
set(OBOL_MICRO_VERSION ${PROJECT_VERSION_PATCH})
set(OBOL_BETA_VERSION)
set(OBOL_VERSION ${PROJECT_VERSION})
string(TOLOWER ${PROJECT_NAME} PROJECT_NAME_LOWER)

string(TIMESTAMP OBOL_BUILD_YEAR "%Y")
math(EXPR OBOL_SO_VERSION ${PROJECT_VERSION_MAJOR}*20)

# Enforce out-of-source builds
if(PROJECT_SOURCE_DIR STREQUAL PROJECT_BINARY_DIR)
  message(FATAL_ERROR "${CMAKE_PROJECT_NAME} requires an out-of-source build. Please create a separate build directory and run 'cmake <path_to_${CMAKE_PROJECT_NAME}> [options]' from there.")
endif()

# ============================================================================
# Git submodule helper
# ============================================================================
# Try to initialise a single git submodule at configure time.
# Call this before using any path that may live in a submodule.
#
#   obol_init_submodule("external/fltk")
#
# Behaviour:
#   1. If <path>/CMakeLists.txt already exists → no-op (already populated).
#   2. Otherwise, check if the path is registered as a gitlink in the git
#      index (mode 160000).  Only if it is do we run
#      "git submodule update --init <path>" — this avoids accidentally
#      kicking off a full network clone for a submodule that hasn't been
#      registered yet.
#   3. If git is unavailable or the command fails → emit a WARNING and
#      continue; callers are expected to gracefully degrade.
macro(obol_init_submodule submodule_path)
  if(OBOL_FETCH_SUBMODULES AND
     NOT EXISTS "${PROJECT_SOURCE_DIR}/${submodule_path}/CMakeLists.txt")
    find_program(_obol_git git)
    if(_obol_git)
      # Check whether this path is actually registered as a git submodule
      # (i.e. has a 160000 gitlink entry in the index).  Without the gitlink,
      # "git submodule update --init" would try to clone from the URL in
      # .gitmodules, which we do NOT want to trigger silently at configure
      # time when the developer hasn't explicitly set up the submodule.
      execute_process(
        COMMAND ${_obol_git} ls-files --stage -- ${submodule_path}
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE _gitlink_output
        RESULT_VARIABLE _gitlink_result
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
      )
      if(_gitlink_result EQUAL 0 AND _gitlink_output MATCHES "^160000 ")
        # Registered gitlink found → safe to initialise
        message(STATUS "Initialising git submodule: ${submodule_path}")
        execute_process(
          COMMAND ${_obol_git} submodule update --init -- ${submodule_path}
          WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
          RESULT_VARIABLE _submodule_result
          OUTPUT_QUIET
          ERROR_QUIET
        )
        if(NOT _submodule_result EQUAL 0)
          message(WARNING
            "Failed to initialise submodule ${submodule_path}. "
            "Run: git submodule update --init ${submodule_path}")
        endif()
        unset(_submodule_result)
      else()
        # Not yet registered as a gitlink — skip silently.
        # Callers will detect the missing directory and degrade gracefully.
      endif()
      unset(_gitlink_output)
      unset(_gitlink_result)
    endif()
    unset(_obol_git)
  endif()
endmacro()

# Set C++ standard requirements
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
message(STATUS "Setting C++ standard: C++${CMAKE_CXX_STANDARD} (required)")

# Add path for Obol-specific utility scripts
list(PREPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# Standard CMake modules
include(CheckCCompilerFlag)
include(CheckCSourceRuns)
include(CheckCXXCompilerFlag)
include(CheckCXXSourceCompiles)
include(CheckIncludeFile)
include(CheckIncludeFileCXX)
include(CheckIncludeFiles)
include(CheckLibraryExists)
include(CheckSymbolExists)
include(CheckStructHasMember)
include(CheckTypeSize)
include(CMakeDependentOption)
include(GNUInstallDirs)
include(FeatureSummary)

# Build type handling
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
  set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS "Debug" "Release" "MinSizeRel" "RelWithDebInfo")
endif()

# ============================================================================
# Build configuration options
# ============================================================================

# Core build options
option(BUILD_SHARED_LIBS "Build shared library when ON, static when OFF" ON)
option(OBOL_BUILD_TESTS "Build unit tests" OFF)
option(OBOL_BUILD_BENCHMARKS "Build standalone performance benchmarks" OFF)
option(OBOL_BUILD_TEST_TOOLS "Build standalone image and test utilities" OFF)
option(OBOL_BUILD_TOOLS "Build standalone Obol developer utilities" OFF)
option(OBOL_BUILD_EXAMPLES "Build example programs and viewers" OFF)
option(OBOL_FETCH_SUBMODULES
  "Initialize missing registered git submodules during configure"
  OFF)

# ---------------------------------------------------------------------------
# FLTK detection and submodule fallback
#
# Priority:
#   1. System FLTK (libfltk1.3-dev / libfltk-dev)
#   2. external/fltk git submodule (populated at configure time when available)
#   3. Disabled — FLTK-based viewers are silently skipped
#
# FLTK viewer options (OBOL_BUILD_VIEWER, OBOL_VIEWER_USE_FLTK_GL, etc.)
# are declared in examples/fltk/CMakeLists.txt where the viewers live.
# Detection and the submodule build live here so that tests/ (which processes
# before examples/) can also use FLTK.
# ---------------------------------------------------------------------------
if(OBOL_BUILD_EXAMPLES OR (OBOL_BUILD_TESTS AND WIN32))
  find_package(FLTK QUIET)
  if(FLTK_FOUND)
    # CMake's built-in FindFLTK module documents FLTK_INCLUDE_DIR (singular),
    # while FLTK's config package exports FLTK_INCLUDE_DIRS. Normalize both
    # forms before consumers are configured.  vcpkg on Windows currently
    # exercises the built-in-module form.
    if(NOT FLTK_INCLUDE_DIRS AND FLTK_INCLUDE_DIR)
      set(FLTK_INCLUDE_DIRS "${FLTK_INCLUDE_DIR}")
    endif()
    # System FLTK builds with Cairo enabled (e.g. Debian/Ubuntu FLTK 1.4)
    # include <cairo.h> from public FLTK headers, which CMake's module-mode
    # FindFLTK omits from FLTK_INCLUDE_DIR.
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
      pkg_check_modules(OBOL_CAIRO QUIET cairo)
      if(OBOL_CAIRO_FOUND)
        list(APPEND FLTK_INCLUDE_DIRS ${OBOL_CAIRO_INCLUDE_DIRS})
        list(REMOVE_DUPLICATES FLTK_INCLUDE_DIRS)
      endif()
    else()
      find_path(OBOL_CAIRO_INCLUDE_DIR cairo.h PATH_SUFFIXES cairo)
      if(OBOL_CAIRO_INCLUDE_DIR)
        list(APPEND FLTK_INCLUDE_DIRS "${OBOL_CAIRO_INCLUDE_DIR}")
        list(REMOVE_DUPLICATES FLTK_INCLUDE_DIRS)
      endif()
    endif()
    if(NOT FLTK_INCLUDE_DIRS)
      message(FATAL_ERROR
        "FLTK reported itself found but provided no include directory")
    endif()
    message(STATUS "FLTK: using system installation (${FLTK_INCLUDE_DIRS})")
  else()
    # System FLTK not found.  Try the explicitly opted-in submodule fallback.
    set(FLTK_LIBRARIES)
    set(FLTK_INCLUDE_DIRS)
    obol_init_submodule("external/fltk")
    if(EXISTS "${PROJECT_SOURCE_DIR}/external/fltk/CMakeLists.txt")
      message(STATUS "FLTK: using external/fltk submodule")
      set(FLTK_BUILD_FLUID        OFF CACHE BOOL "Build FLTK fluid tool"         FORCE)
      set(FLTK_BUILD_FLTK_OPTIONS OFF CACHE BOOL "Build FLTK fltk-options tool"  FORCE)
      set(FLTK_BUILD_TEST         OFF CACHE BOOL "Build FLTK test/demo programs"  FORCE)
      set(FLTK_BUILD_EXAMPLES     OFF CACHE BOOL "Build FLTK example programs"    FORCE)
      set(FLTK_BUILD_FORMS        OFF CACHE BOOL "Build FLTK forms library"       FORCE)
      # FLTK_BUILD_GL is set by examples/fltk/CMakeLists.txt based on
      # OBOL_VIEWER_USE_FLTK_GL; default ON here so the submodule is usable.
      if(NOT DEFINED FLTK_BUILD_GL)
        set(FLTK_BUILD_GL         ON  CACHE BOOL "Build FLTK OpenGL library"      FORCE)
      endif()
      set(FLTK_BUILD_SHARED_LIBS  OFF CACHE BOOL "Build FLTK shared libraries"    FORCE)
      # CMAKE_UNITY_BUILD is a project-wide default, but vendored FLTK 1.3
      # contains translation-unit-local helpers with repeated names.  Combining
      # those implementation files changes their linkage domain and fails the
      # build.  Keep unity enabled for Obol while creating third-party targets
      # with their upstream compilation boundaries intact.
      set(_obol_unity_build "${CMAKE_UNITY_BUILD}")
      set(CMAKE_UNITY_BUILD OFF)
      add_subdirectory("${PROJECT_SOURCE_DIR}/external/fltk" fltk_build EXCLUDE_FROM_ALL)
      set(CMAKE_UNITY_BUILD "${_obol_unity_build}")
      unset(_obol_unity_build)
      set(FLTK_FOUND TRUE)
      set(FLTK_LIBRARIES fltk)
      if(TARGET fltk_gl)
        list(APPEND FLTK_LIBRARIES fltk_gl)
      endif()
      set(FLTK_INCLUDE_DIRS
          "${PROJECT_SOURCE_DIR}/external/fltk"
          "${CMAKE_BINARY_DIR}/fltk_build")
    else()
      message(STATUS "FLTK: not found (no system package, no external/fltk submodule) – FLTK viewers disabled")
    endif()
  endif()
else()
  set(FLTK_FOUND FALSE)
  message(STATUS "FLTK: skipped because neither examples nor Windows tests need it")
endif()

# Internal alias used throughout src/ for Windows shared/static detection
set(OBOL_BUILD_SHARED_LIBS ${BUILD_SHARED_LIBS})

# Documentation: optional Doxygen API reference.  OBOL_BUILD_DOCS is the
# single documentation switch; the old OBOL_BUILD_DOCUMENTATION* family was
# never wired into the current build and has been retired.
option(OBOL_BUILD_DOCS "Build Doxygen API documentation" OFF)
if(OBOL_BUILD_DOCS)
  find_package(Doxygen QUIET)
  if(DOXYGEN_FOUND)
    configure_file(
      "${PROJECT_SOURCE_DIR}/docs/Doxyfile.in"
      "${CMAKE_BINARY_DIR}/docs/Doxyfile"
      @ONLY)
    install(DIRECTORY "${CMAKE_BINARY_DIR}/docs/doxygen/html"
      DESTINATION "${CMAKE_INSTALL_DOCDIR}/html"
      COMPONENT documentation
      OPTIONAL)
    add_custom_target(obol_docs
      COMMAND ${CMAKE_COMMAND} -E make_directory
              "${CMAKE_BINARY_DIR}/docs/doxygen"
      COMMAND ${DOXYGEN_EXECUTABLE} "${CMAKE_BINARY_DIR}/docs/Doxyfile"
      WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
      COMMENT "Generating Obol API documentation with Doxygen"
      VERBATIM)
    message(STATUS "Doxygen found: API docs target 'obol_docs' is available")
  else()
    message(WARNING "OBOL_BUILD_DOCS=ON but Doxygen was not found; docs target will not be created")
  endif()
endif()

# Feature options
# OpenGL backend toggles:
#   Both ON  (default when both detected) → dual-GL mode
#   SWRAST only                           → software-rasterizer-only (headless/offscreen)
#   SYSTEM_GL only                        → system OpenGL only, no software fallback
#   Both OFF                              → no OpenGL at all (custom context drivers only)
#
# Probe availability to set sensible defaults.  Initialize a registered OSMesa
# submodule before checking its presence, otherwise OBOL_FETCH_SUBMODULES would
# not affect the default value on a clean checkout.
find_package(OpenGL QUIET)
if(OpenGL_FOUND)
  set(_obol_sysgl_default ON)
else()
  set(_obol_sysgl_default OFF)
endif()
option(OBOL_BUILD_BUNDLED_OSMESA
    "Build Obol's OSMesa submodule instead of using a compatible installed OSMesa"
    ON)
# If the caller explicitly disabled software rasterization, do not initialize
# a missing submodule merely because the bundle option defaults to ON.  When
# the backend option is unspecified, populate the submodule before deriving
# its default so a clean checkout with fetching enabled behaves correctly.
set(_obol_swrast_explicitly_set OFF)
if(DEFINED OBOL_USE_SWRAST)
  set(_obol_swrast_explicitly_set ON)
endif()
if(OBOL_BUILD_BUNDLED_OSMESA AND
   (NOT _obol_swrast_explicitly_set OR OBOL_USE_SWRAST))
  obol_init_submodule("external/osmesa")
endif()
if(EXISTS "${PROJECT_SOURCE_DIR}/external/osmesa/CMakeLists.txt")
  set(_obol_swrast_default ON)
else()
  set(_obol_swrast_default OFF)
endif()
option(OBOL_USE_SYSTEM_GL
    "Enable system OpenGL backend"
    ${_obol_sysgl_default})
option(OBOL_USE_SWRAST
    "Enable software rasterizer (OSMesa) backend for headless/offscreen rendering"
    ${_obol_swrast_default})
unset(_obol_sysgl_default)
unset(_obol_swrast_default)
unset(_obol_swrast_explicitly_set)
# Thread safety is now unconditional (all #ifdef OBOL_THREADSAFE guards were
# removed in Phase 3).  OBOL_THREADSAFE is kept as a no-op option for backward
# compatibility only; it has no effect on the build.
option(OBOL_THREADSAFE "Deprecated – thread safety is now always on; kept for compatibility" ON)

# NodeKits, draggers, and manipulators form one required dependency chain in
# modern Obol. The old independent switches admitted link-incomplete builds
# (for example manipulators without their dragger base classes), so these
# components are now always present.
set(HAVE_NODEKITS ON)
set(HAVE_DRAGGERS ON)
set(HAVE_MANIPULATORS ON)
option(OBOL_PROFILING
    "Compile in the profiling subsystem (runtime collection remains off by default)"
    ON)

# Code coverage (GCC/Clang only; builds with --coverage flags and provides a
# 'coverage' target that runs CTest then generates an lcov HTML report)
option(OBOL_COVERAGE "Enable code coverage instrumentation (GCC/Clang)" OFF)

# ThreadSanitizer (GCC/Clang only; adds -fsanitize=thread to detect data races
# at runtime).  Mutually exclusive with OBOL_COVERAGE and address sanitizer.
# Usage:
#   cmake -DOBOL_TSAN=ON -DCMAKE_BUILD_TYPE=RelWithDebInfo ...
#   cmake --build <dir> && ctest
option(OBOL_TSAN "Enable ThreadSanitizer instrumentation (GCC/Clang)" OFF)
option(OBOL_ASAN_UBSAN
  "Enable AddressSanitizer and UndefinedBehaviorSanitizer instrumentation"
  OFF)

# Extra warning flags for the Obol library target (GCC/Clang only).
# Applied via target_compile_options so external dependencies are unaffected.
#
# Flags applied when OBOL_WARNINGS=ON:
#   -Wall               catch a broad set of common problems
#   -Wextra             additional checks beyond -Wall
#   -Wundef             warn when an undefined identifier is used in #if
#   -Wshadow            warn when a local variable shadows a member or outer variable
#   -Wno-long-long      suppress warnings about 'long long' (valid in C++11 and later)
#   -Wpedantic          enforce strict ISO C++17.  The codebase now uses [[maybe_unused]]
#                       (C++17) instead of __attribute__((__unused__)).  The generated
#                       parser files (evaluator_tab.cpp + so_eval.ic) use internal
#                       __attribute__ annotations from the bison/flex skeletons; these
#                       are guarded by the tools' own ifdef machinery and do not require
#                       any suppression.
#   -Wformat-nonliteral warn when a format string argument to printf/strftime is not a
#                       string literal and cannot be checked at compile time.  The two
#                       intentional pass-through strftime calls in SbTime::formatDate()
#                       are suppressed with a local GCC diagnostic pragma.
#   -Wmaybe-uninitialized  warn when a variable may be used before it is initialized.
#   -Wmissing-declarations  warn when a non-static function has no prior declaration.
#                           All 30 instances were fixed: static functions gained the
#                           static keyword; cross-TU helpers gained forward declarations;
#                           missing header declarations were added to glp.h and
#                           SoNodeKitPath.h.
#   -Wredundant-decls       warn when a symbol is declared more than once in the same
#                           scope.  All 80 instances were fixed: the duplicate
#                           SbAtexitStaticInternal declaration was removed from
#                           CoinTidbits.h (SuUtils.h is now included instead);
#                           redundant forward decls in SoGLDriverDatabase.cpp and glp.h
#                           were removed; the flex-generated so_eval.ic include is
#                           wrapped with a diagnostic pragma.
#
# Flags intentionally NOT applied and why (sourced from brlcad_CMakeLists.txt):
#   -Wfloat-equal  Not viable: 3D geometry code legitimately compares floating-
#                  point values against exact constants (0.0, 1.0) to test for
#                  degenerate cases (zero-length vectors, identity matrices, etc.).
#                  Suppressing all 300+ such comparisons would bloat the code
#                  with meaningless casts and obscure the intent.
#   -Wbad-function-cast  C-only flag; not applicable to the C++ Obol library.
#   -Wc++-compat         C-only flag; not applicable.
#   -Winline       Too noisy: brlcad explicitly uses -Wno-inline for g++ because
#                  GCC spews unquellable bogus warnings on default constructors.
#   -Wdocumentation  Clang only; currently produces ~9000 warnings against the
#                    Doxygen comment headers.  Not viable until the doc comments
#                    are brought into conformance.
#   -Wmissing-field-initializers  ~207 warnings; deferred to a future clean-up pass.
option(OBOL_WARNINGS "Enable extra warning flags (-Wall -Wextra -Wundef -Wshadow -Wpedantic -Wformat-nonliteral -Wmaybe-uninitialized -Wmissing-declarations -Wredundant-decls -Wcast-qual) on the Obol target" ON)
option(OBOL_WARNINGS_AS_ERRORS
  "Treat warnings from Obol sources as build errors (external dependencies are unaffected)"
  OFF)

set(_obol_warning_flags "")
if(OBOL_WARNINGS AND NOT MSVC)
  foreach(_flag Wall Wextra Wundef Wshadow Wno-long-long Wpedantic Wformat-nonliteral Wmaybe-uninitialized Wmissing-declarations Wredundant-decls Wcast-qual)
    check_cxx_compiler_flag("-${_flag}" OBOL_CXX_HAS_${_flag})
    if(OBOL_CXX_HAS_${_flag})
      list(APPEND _obol_warning_flags "-${_flag}")
    endif()
  endforeach()
endif()
if(OBOL_WARNINGS_AS_ERRORS)
  if(MSVC)
    list(APPEND _obol_warning_flags /WX)
  else()
    check_cxx_compiler_flag("-Werror" OBOL_CXX_HAS_Werror)
    if(NOT OBOL_CXX_HAS_Werror)
      message(FATAL_ERROR
        "OBOL_WARNINGS_AS_ERRORS requires compiler support for -Werror")
    endif()
    list(APPEND _obol_warning_flags -Werror)
  endif()
endif()
set(OBOL_WARNING_FLAGS "${_obol_warning_flags}" CACHE INTERNAL
    "Compiler warning flags applied to the Obol library target" FORCE)
if(OBOL_WARNING_FLAGS)
  message(STATUS "Obol warning flags: ${OBOL_WARNING_FLAGS}")
endif()

# Build optimization options
option(OBOL_USE_UNITY_BUILD "Batch source files into unity build units for faster compilation (CMake 3.16+)" ON)

# Thread debugging (requires C++11 thread support)
check_include_file_cxx(thread HAVE_STD_THREAD)

# ============================================================================
# Installation paths configuration
# ============================================================================

# Obol-specific data directory
set(CMAKE_INSTALL_DATADIR "${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}")

# ============================================================================
# Dependency management
# ============================================================================

# Initialize lists for target properties (modern approach)
set(OBOL_TARGET_LINK_LIBRARIES)
set(OBOL_TARGET_INCLUDE_DIRECTORIES)
set(OBOL_TARGET_LINK_LIBRARIES_GL)

# ============================================================================
# OpenGL backend selection
# ============================================================================
# OBOL_USE_SWRAST and OBOL_USE_SYSTEM_GL are set above.  Derive the actual
# build mode from them:
#
#   OBOL_USE_SWRAST=OFF, OBOL_USE_SYSTEM_GL=OFF  →  no-OpenGL build
#   OBOL_USE_SWRAST=ON,  OBOL_USE_SYSTEM_GL=OFF  →  software-rasterizer only
#   OBOL_USE_SWRAST=OFF, OBOL_USE_SYSTEM_GL=ON   →  system-GL only
#   OBOL_USE_SWRAST=ON,  OBOL_USE_SYSTEM_GL=ON   →  dual-GL (system primary,
#                                                      swrast secondary)
#
# NOTE: the project's own name-mangled OSMesa build (external/osmesa
# submodule with USE_MGL_NAMESPACE) is used for OBOL_USE_SWRAST.
# The system libosmesa6-dev package is intentionally NOT used — its symbols
# are not name-mangled and would collide with system libGL in a dual build.
# ============================================================================

if(NOT OBOL_USE_SWRAST AND NOT OBOL_USE_SYSTEM_GL)
  # ── No-OpenGL build ────────────────────────────────────────────────────
  message(STATUS "No-OpenGL build: both OBOL_USE_SWRAST and OBOL_USE_SYSTEM_GL are OFF")
  set(HAVE_OPENGL 0)
  set(OBOL_OUTPUT_NAME "Obol-nogl")
  add_definitions(-DOBOL_NO_OPENGL)
  message(STATUS "Library will be named: lib${OBOL_OUTPUT_NAME}")

elseif(OBOL_USE_SWRAST AND NOT OBOL_USE_SYSTEM_GL)
  # ── Software-rasterizer-only build ─────────────────────────────────────
  message(STATUS "Software-rasterizer-only build (no system OpenGL)")
  find_package(OSMesa REQUIRED)
  if(OSMesa_FOUND)
    set(HAVE_OPENGL 1)
    set(HAVE_OSMESA 1)
    if(TARGET OSMesa::OSMesa)
      list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL OSMesa::OSMesa)
    elseif(TARGET osmesa_interface)
      list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL osmesa_interface)
      list(APPEND OBOL_TARGET_INCLUDE_DIRECTORIES ${OSMesa_INCLUDE_DIRS})
    else()
      list(APPEND OBOL_TARGET_INCLUDE_DIRECTORIES ${OSMesa_INCLUDE_DIRS})
      list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL ${OSMesa_LIBRARIES})
    endif()
    message(STATUS "Using software rasterizer for offscreen/headless rendering")
  endif()
  add_definitions(-DOBOL_SWRAST_BUILD)
  set(OBOL_OUTPUT_NAME "Obol-swrast")
  message(STATUS "Library will be named: lib${OBOL_OUTPUT_NAME}")

else()
  # ── System-GL build (OBOL_USE_SYSTEM_GL=ON) ────────────────────────────
  # Covers both system-only and dual (system + swrast).
  find_package(OpenGL REQUIRED)
  set(HAVE_OPENGL 1)
  if(OpenGL_OpenGL_FOUND AND TARGET OpenGL::OpenGL)
    list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL OpenGL::OpenGL)
  elseif(OpenGL_GL_FOUND AND TARGET OpenGL::GL)
    list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL OpenGL::GL)
  elseif(OPENGL_gl_LIBRARY)
    list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL ${OPENGL_gl_LIBRARY})
  endif()
  # On Unix/Linux, detect GLX for offscreen rendering support
  if(UNIX AND NOT APPLE)
    find_package(X11 QUIET)
    if(X11_FOUND AND X11_X11_LIB)
      include(CheckIncludeFileCXX)
      set(CMAKE_REQUIRED_INCLUDES ${X11_INCLUDE_DIR} ${OPENGL_INCLUDE_DIR})
      check_include_file_cxx("GL/glx.h" HAVE_GLX_H)
      if(HAVE_GLX_H)
        set(HAVE_GLX 1)
        # Keep the installed static target relocatable.  FindX11's imported
        # target is rediscovered by obol-config.cmake instead of baking the
        # build machine's absolute libX11 path into the export.
        list(APPEND OBOL_TARGET_LINK_LIBRARIES_GL X11::X11)
        list(APPEND OBOL_TARGET_INCLUDE_DIRECTORIES ${X11_INCLUDE_DIR})
        message(STATUS "GLX offscreen rendering support enabled")
      endif()
    endif()
  endif()

  if(OBOL_USE_SWRAST)
    # ── Dual-GL build: system OpenGL primary, software rasterizer secondary ─
    # gl_osmesa.cpp is compiled separately with OSMesa headers so that
    # mgl*-mangled OSMesa symbols coexist with system gl* symbols.
    find_package(OSMesa REQUIRED)
    if(NOT OSMesa_FOUND)
      message(FATAL_ERROR
          "OBOL_USE_SWRAST=ON requires the external/osmesa submodule.\n"
          "Run: git submodule update --init external/osmesa")
    endif()
    # Collect OSMesa include dirs and link libraries for the per-file target
    if(TARGET osmesa_interface)
      set(OBOL_OSMESA_INCLUDE_DIRS "${OSMesa_INCLUDE_DIRS}")
      set(OBOL_OSMESA_LIBRARIES osmesa_interface)
    elseif(TARGET OSMesa::OSMesa)
      get_target_property(_osmesa_inc OSMesa::OSMesa INTERFACE_INCLUDE_DIRECTORIES)
      set(OBOL_OSMESA_INCLUDE_DIRS "${_osmesa_inc}")
      set(OBOL_OSMESA_LIBRARIES OSMesa::OSMesa)
    else()
      set(OBOL_OSMESA_INCLUDE_DIRS "${OSMesa_INCLUDE_DIRS}")
      set(OBOL_OSMESA_LIBRARIES "${OSMesa_LIBRARIES}")
    endif()
    add_definitions(-DOBOL_SWRAST_BUILD -DOBOL_DUAL_GL_BUILD)
    set(OBOL_OUTPUT_NAME "Obol")
    message(STATUS "Dual-GL build: system OpenGL + software rasterizer in one library")
  else()
    # ── System-GL-only build ───────────────────────────────────────────────
    set(OBOL_OUTPUT_NAME "Obol")
    message(STATUS "Using system OpenGL")
  endif()
  message(STATUS "Library will be named: lib${OBOL_OUTPUT_NAME}")
endif()

list(APPEND OBOL_TARGET_LINK_LIBRARIES ${OBOL_TARGET_LINK_LIBRARIES_GL})

# Threading support
find_package(Threads REQUIRED)
set(HAVE_THREADS 1)
if(CMAKE_USE_WIN32_THREADS_INIT)
  set(USE_W32THREAD 1)
  set(OBOL_THREADID_TYPE DWORD)
elseif(CMAKE_USE_PTHREADS_INIT)
  set(USE_PTHREAD 1)
  set(OBOL_THREADID_TYPE pthread_t)
endif()
list(APPEND OBOL_TARGET_LINK_LIBRARIES Threads::Threads)

# ============================================================================
# Build environment configuration
# ============================================================================

# Output directories (consistent for all configurations)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

# Multi-config generators (Visual Studio, Xcode)
foreach(_config ${CMAKE_CONFIGURATION_TYPES})
  string(TOUPPER ${_config} _config)
  set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
  set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/lib")
  set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${_config} "${CMAKE_BINARY_DIR}/bin")
endforeach()


# Platform-specific compiler settings
if(MSVC)
  # MSVC-specific options
  option(OBOL_BUILD_MSVC_STATIC_RUNTIME "Build against the static Microsoft Visual C runtime library" OFF)

  if(MSVC_VERSION GREATER_EQUAL 1500)
    option(OBOL_BUILD_MSVC_MP "Enable build with multiple processes in Visual Studio" ON)
  else()
    set(OBOL_BUILD_MSVC_MP OFF CACHE BOOL "Compiler option /MP requires at least Visual Studio 2008 (VS9) or newer" FORCE)
  endif()

  if(OBOL_BUILD_MSVC_MP)
    add_compile_options(/MP)
  endif()

  # Enable C++ exception handling
  add_compile_options(/EHsc /Zc:__cplusplus)

  # Static runtime linking
  if(OBOL_BUILD_MSVC_STATIC_RUNTIME)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  endif()

  # MSVC-specific definitions
  add_compile_definitions(
    NOMINMAX
    _CRT_NONSTDC_NO_DEPRECATE
    _CRT_SECURE_NO_DEPRECATE 
    _CRT_SECURE_NO_WARNINGS
    _USE_MATH_DEFINES)
else()
  # Non-MSVC platforms
  if(APPLE)
    add_definitions(-DGL_SILENCE_DEPRECATION)
  endif()
endif()

set(HAVE_GZDOPEN 1)
if(WIN32)
  set(HAVE_WIN32_API 1)
  set(HAVE_WGL 1)
  set(HAVE_IO_H 1)
  set(HAVE_GETENVIRONMENTVARIABLE 1)
  if(MINGW)
    set(OBOL_DEFAULT_SHARED_POSTFIX "")
    set(OBOL_DEFAULT_STATIC_POSTFIX "")
  else()
    # On Windows the major version number is part of the library name
    set(OBOL_DEFAULT_SHARED_POSTFIX ${PROJECT_VERSION_MAJOR})
    set(OBOL_DEFAULT_STATIC_POSTFIX ${PROJECT_VERSION_MAJOR}s)
  endif()
  if(OBOL_BUILD_SHARED_LIBS)
    set(OBOL_DEFAULT_POSTFIX ${OBOL_DEFAULT_SHARED_POSTFIX})
    set(OBOL_LIBRARY_SUFFIX ${CMAKE_SHARED_LIBRARY_SUFFIX})
    add_definitions(-DOBOL_MAKE_DLL)
  else()
    set(OBOL_DEFAULT_POSTFIX ${OBOL_DEFAULT_STATIC_POSTFIX})
    set(OBOL_LIBRARY_SUFFIX ${CMAKE_STATIC_LIBRARY_SUFFIX})
  endif()
  set(CMAKE_RELEASE_POSTFIX "${OBOL_DEFAULT_POSTFIX}"
    CACHE STRING "Default filename postfix for libraries under configuration Release" FORCE)
  set(CMAKE_MINSIZEREL_POSTFIX "${OBOL_DEFAULT_POSTFIX}"
    CACHE STRING "Default filename postfix for libraries under configuration MinSizeRel" FORCE)
  set(CMAKE_RELWITHDEBINFO_POSTFIX "${OBOL_DEFAULT_POSTFIX}"
    CACHE STRING "Default filename postfix for libraries under configuration RelWithDebInfo" FORCE)
  set(CMAKE_DEBUG_POSTFIX "${OBOL_DEFAULT_POSTFIX}d"
    CACHE STRING "Default filename postfix for libraries under configuration Debug" FORCE)

  set(OBOL_RELEASE_SYSTEM_LIBRARY_NAME Obol${CMAKE_RELEASE_POSTFIX}${OBOL_LIBRARY_SUFFIX})
  set(OBOL_DEBUG_SYSTEM_LIBRARY_NAME Obol${CMAKE_DEBUG_POSTFIX}${OBOL_LIBRARY_SUFFIX})
elseif(APPLE)
  # macOS-specific settings (minimal)
  if(POLICY CMP0042)
    cmake_policy(SET CMP0042 NEW)
  endif()

  if(POLICY CMP0068)
    cmake_policy(SET CMP0068 NEW)
  endif()

  # Basic macOS linking
  list(APPEND OBOL_TARGET_LINK_LIBRARIES "-framework CoreFoundation" "-framework CoreGraphics")
  set(OBOL_EXTRA_LDFLAGS " -lObol -Wl,-framework,OpenGL")

  set(OBOL_RELEASE_SYSTEM_LIBRARY_NAME "$<TARGET_FILE_NAME:${PROJECT_NAME}>")
  set(OBOL_DEBUG_SYSTEM_LIBRARY_NAME "$<TARGET_FILE_NAME:${PROJECT_NAME}>")
else()
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)

  set(OBOL_RELEASE_SYSTEM_LIBRARY_NAME "$<TARGET_FILE_NAME:${PROJECT_NAME}>")
  set(OBOL_DEBUG_SYSTEM_LIBRARY_NAME "$<TARGET_FILE_NAME:${PROJECT_NAME}>")
endif()

# Essential header checks only
check_include_file(unistd.h HAVE_UNISTD_H)
check_include_file(sys/time.h HAVE_SYS_TIME_H)
check_include_file(sys/types.h HAVE_SYS_TYPES_H)
check_include_file(sys/stat.h HAVE_SYS_STAT_H)
check_include_file(time.h HAVE_TIME_H)
check_include_files("stdlib.h;stdarg.h;string.h;float.h" STDC_HEADERS)

# Platform-specific detection (simplified)
check_include_file(windows.h HAVE_WINDOWS_H)
if(HAVE_WINDOWS_H)
  check_include_file(direct.h HAVE_DIRECT_H)
  check_symbol_exists(LoadLibrary windows.h HAVE_WINDLL_RUNTIME_BINDING)
else()
  # Dynamic library loading support
  check_include_file(dlfcn.h HAVE_DLFCN_H)
  if(HAVE_DLFCN_H)
    set(HAVE_DL_LIB 1)
    list(APPEND OBOL_TARGET_LINK_LIBRARIES ${CMAKE_DL_LIBS})
  endif()
endif()

# OpenGL header detection
# Only check for system GL headers when system GL is the primary backend.
# In swrast-only mode the OSMesa headers are used exclusively.
if(OBOL_USE_SYSTEM_GL)
  if(WIN32)
    # The Windows SDK's GL/gl.h requires windows.h to be included first, so a
    # standalone check_include_file() probe gives a false negative.
    set(HAVE_GL_GL_H 1)
  else()
    check_include_file(GL/gl.h HAVE_GL_GL_H)
    check_include_file(OpenGL/gl.h HAVE_OPENGL_GL_H)
    check_include_files("GL/gl.h;GL/glext.h" HAVE_GL_GLEXT_H)
    check_include_files("OpenGL/gl.h;OpenGL/glext.h" HAVE_OPENGL_GLEXT_H)
  endif()
endif()

if(HAVE_WINDOWS_H)
  set(SIM_INCLUDE_WINDOWS_H "#include <windows.h>")
else()
  set(SIM_INCLUDE_WINDOWS_H "/* #include <windows.h> - not needed on system */")
endif()

if(NOT OBOL_USE_SWRAST AND NOT OBOL_USE_SYSTEM_GL)
  # No-OpenGL build: gl-headers.h will include the bundled type/constant stubs.
  set(SIM_INCLUDE_GL_H "#include <Inventor/system/gl_stub.h>")
  set(SIM_INCLUDE_GLEXT_H "/* no-OpenGL build: no OpenGL extension headers */")
  set(SIM_GL_GLEXT_PROTOTYPES_DEFINE "/* no-OpenGL build: GL_GLEXT_PROTOTYPES not set */")
  message(STATUS "No-OpenGL build: using bundled GL type/constant stubs")
elseif(OBOL_USE_SWRAST AND NOT OBOL_USE_SYSTEM_GL)
  # Software-rasterizer-only: use OSMesa headers exclusively.
  # OSMesa's gl.h already includes OSMesa/glext.h, so no system glext needed.
  # Mixing system GL/glext.h with OSMesa's MGL-mangled headers causes symbol
  # conflicts that corrupt the heap at runtime.
  set(SIM_INCLUDE_GL_H "#include <OSMesa/osmesa.h>
  #include <OSMesa/gl.h>")
  set(SIM_INCLUDE_GLEXT_H "/* OSMesa/gl.h already includes OSMesa/glext.h - system GL/glext.h must NOT be included */")
  set(SIM_GL_GLEXT_PROTOTYPES_DEFINE "#define GL_GLEXT_PROTOTYPES 1")
  message(STATUS "Using software-rasterizer (OSMesa) headers for GL with automatic MGL name mangling")
else()
  # System OpenGL backend (system-only or dual)
  if(HAVE_GL_GL_H)
    set(SIM_INCLUDE_GL_H "#include <GL/gl.h>")
  elseif(HAVE_OPENGL_GL_H)
    set(SIM_INCLUDE_GL_H "#include <OpenGL/gl.h>")
  else()
    set(SIM_INCLUDE_GL_H "#error \"don't know how to include gl.h header\"")
  endif()
  if(HAVE_GL_GLEXT_H)
    set(SIM_INCLUDE_GLEXT_H "#include <GL/glext.h>")
  elseif(HAVE_OPENGL_GLEXT_H)
    set(SIM_INCLUDE_GLEXT_H "#include <OpenGL/glext.h>")
  else()
    set(SIM_INCLUDE_GLEXT_H "/* #include <GL/glext.h> - not found on system */")
  endif()
  set(SIM_GL_GLEXT_PROTOTYPES_DEFINE "#define GL_GLEXT_PROTOTYPES 1")
endif()

# getcwd detection (POSIX vs Windows)
check_symbol_exists(getcwd unistd.h HAVE_GETCWD)
if(NOT HAVE_GETCWD)
  check_symbol_exists(_getcwd direct.h HAVE__GETCWD)
endif()

# C++ function name support
check_symbol_exists(__func__ "" FUNC)
if(FUNC)
  set(HAVE_C_COMPILER_FUNCTION_NAME_VAR __func__)
  set(HAVE_CPP_COMPILER_FUNCTION_NAME_VAR __func__)
else()
  check_symbol_exists(__FUNCTION__ "" FUNCTION)
  if(FUNCTION)
    set(HAVE_C_COMPILER_FUNCTION_NAME_VAR __FUNCTION__)
    set(HAVE_CPP_COMPILER_FUNCTION_NAME_VAR __FUNCTION__)
  endif()
endif()

if(NOT HAVE_UNISTD_H)
  add_definitions(-DYY_NO_UNISTD_H)
endif()

# Dynamic linking capability detection (simplified)
if(HAVE_WINDLL_RUNTIME_BINDING OR HAVE_DL_LIB)
  set(HAVE_DYNAMIC_LINKING 1)
endif()

# Simple feature flags
if(HAVE_THREADS)
  set(FEAT_HAVE_THREADS 1)
else()
  set(FEAT_HAVE_THREADS 0)
endif()
# Thread safety is unconditional — always report it as enabled.
set(FEAT_HAVE_SAFETHREAD 1)

include(ObolInstrumentation)

# ============================================================================
# Add subdirectories
# ============================================================================

# PNG decoding and encoding is part of SbImage's built-in functionality, not
# test infrastructure. Compile the bundled implementation as object code so
# both shared and static Obol libraries contain it without exposing a private,
# non-installed dependency in the package export.
add_library(obol_lodepng_objects OBJECT
  "${PROJECT_SOURCE_DIR}/external/lodepng.cpp")
target_include_directories(obol_lodepng_objects PUBLIC
  "${PROJECT_SOURCE_DIR}/external")
set_target_properties(obol_lodepng_objects PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_STANDARD 17
  CXX_STANDARD_REQUIRED ON
  CXX_EXTENSIONS OFF)
message(STATUS "Using bundled lodepng from external/lodepng.cpp")

add_subdirectory(include)
add_subdirectory(src)

if(OBOL_BUILD_TESTS)
  enable_testing()
  # The GTest suite is the only supported test entry point.  The old
  # registry-based test graph is intentionally not part of the build.
  add_subdirectory(tests/framework)
endif()

if(OBOL_BUILD_BENCHMARKS)
  add_subdirectory(tests/benchmarks)
endif()

if(OBOL_BUILD_TEST_TOOLS)
  add_subdirectory(tests/tools)
endif()

if(OBOL_BUILD_TOOLS)
  add_subdirectory(tools/profiler)
endif()

# Examples are useful for standalone Obol development, but package builds do
# not need to compile them merely to provide the retained scene graph.
if(OBOL_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

# ============================================================================
# Code coverage report target (lcov + genhtml)
# Enabled when -DOBOL_COVERAGE=ON (see flags block above, before add_subdirectory).
#
# Usage:
#   cmake -DOBOL_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug ...
#   cmake --build <build_dir>
#   cmake --build <build_dir> --target coverage
#
# The target:
#   1. Resets all coverage counters.
#   2. Runs ctest (all registered tests).
#   3. Captures coverage data with lcov, filtering out system headers and
#      third-party code (external/, upstream/).
#   4. Generates an HTML report in <build>/coverage_report/.
# ============================================================================
if(OBOL_COVERAGE AND LCOV_EXECUTABLE AND GENHTML_EXECUTABLE)
  set(COVERAGE_OUTPUT_DIR "${CMAKE_BINARY_DIR}/coverage_report")
  set(COVERAGE_INFO_FILE  "${CMAKE_BINARY_DIR}/coverage.info")

  add_custom_target(coverage
    COMMENT "Collecting lcov coverage data and generating HTML report"

    # 1. Reset counters
    COMMAND ${LCOV_EXECUTABLE}
        --zerocounters
        --directory "${CMAKE_BINARY_DIR}"

    # 2. Run all registered tests; continue even if some tests fail so that
    #    coverage data is captured from passing tests.  A CMake script wrapper
    #    is used to execute ctest and suppress its non-zero exit code.
    COMMAND ${CMAKE_COMMAND}
        -DCTEST_COMMAND=${CMAKE_CTEST_COMMAND}
        -DBUILD_CONFIG=$<CONFIG>
        -DTEST_TIMEOUT=120
        -P "${CMAKE_CURRENT_LIST_DIR}/cmake/run_tests_for_coverage.cmake"

    # 3. Capture coverage data
    COMMAND ${LCOV_EXECUTABLE}
        --capture
        --directory "${CMAKE_BINARY_DIR}"
        --output-file "${COVERAGE_INFO_FILE}"
        --rc branch_coverage=1
        --ignore-errors mismatch

    # 4. Remove noise: system headers and external / upstream subtrees
    COMMAND ${LCOV_EXECUTABLE}
        --remove "${COVERAGE_INFO_FILE}"
        "/usr/*"
        "${CMAKE_SOURCE_DIR}/external/*"
        "${CMAKE_SOURCE_DIR}/upstream/*"
        --output-file "${COVERAGE_INFO_FILE}"
        --ignore-errors unused

    # 5. Generate HTML report
    COMMAND ${GENHTML_EXECUTABLE}
        "${COVERAGE_INFO_FILE}"
        --output-directory "${COVERAGE_OUTPUT_DIR}"
        --branch-coverage
        --title "Obol Coverage Report"

    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
  )

  message(STATUS
    "Run 'cmake --build <dir> --target coverage' to generate the HTML report")
  message(STATUS "  Report will be written to: ${COVERAGE_OUTPUT_DIR}")
endif()

# ============================================================================
# Feature summary
# ============================================================================

add_feature_info(ThreadSafe FEAT_HAVE_SAFETHREAD "Thread safe render traversals (always on)")
add_feature_info(ThreadSanitizer OBOL_TSAN "ThreadSanitizer instrumentation")
add_feature_info(Profiler OBOL_PROFILING
  "Profiling support (runtime collection is off by default)")

feature_summary(WHAT ALL
  INCLUDE_QUIET_PACKAGES
  DESCRIPTION "Enabled Features:"
  VAR enabledFeaturesText)
message(STATUS "${enabledFeaturesText}")

# Local Variables:
# tab-width: 8
# mode: cmake
# indent-tabs-mode: t
# End:
# ex: shiftwidth=2 tabstop=8 cino=N-s
