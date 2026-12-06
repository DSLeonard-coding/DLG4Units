include_guard(GLOBAL)
#CSP.cmake  Douglas S. Leonard, 2026, MIT license with attribution.
#
#Provides one-liner in-tree wrapper to CPM project management, ie dependency repo fetching.
# See github.com/DSLeonard-coding/DSLGetRepos   for documentation.

#a better guard that prevents other versions from loading in subprojects:
# uses historical name, doesn't matter.
get_property(_dgr_already_loaded GLOBAL PROPERTY DSL_GET_REPO_LOADED)
if(_dgr_already_loaded)
    return()
endif()
set_property(GLOBAL PROPERTY DSL_GET_REPO_LOADED TRUE)

include("${CMAKE_CURRENT_LIST_DIR}/CPM.cmake")
set(CPM_INCLUDE_ALL_IN_PACKAGE_LOCK ON)

# Filter CPM's lock recorder instead of switching recording off while we work.
# The flag CPM_PACKAGE_LOCK_ENABLED stays as CPM set it, so every nested CPMAddPackage and
# dsl_* call, at any depth, records normally.  Only our internal names are dropped here:
# ${NAME}_FETCH and ${NAME}_BUILD.  The real ${NAME} entry is written by _dsl_repo_impl.
#
# CMake keeps the previous definition callable as _cpm_add_to_package_lock.  This must be
# defined exactly once (the load guard above ensures it), or it would call itself forever.
# It must also come before the first CPMAddPackage call.
function(cpm_add_to_package_lock name)
    if(name MATCHES "_(FETCH|BUILD)$")
        return()
    endif()
    _cpm_add_to_package_lock(${name} ${ARGN})
endfunction()

set(CPM_LOCK_FILE "${CMAKE_SOURCE_DIR}/package-lock.cmake" CACHE FILEPATH "CPM lock file")

# Use the local-override copy only if it was generated from this exact lock
set(_dgr_lock "${CPM_LOCK_FILE}")
get_filename_component(_dgr_lock_dir "${CPM_LOCK_FILE}" DIRECTORY)
set(_dgr_local_lock "${_dgr_lock_dir}/package-lock.local.cmake")
if(EXISTS "${_dgr_local_lock}" AND EXISTS "${CPM_LOCK_FILE}")
    file(SHA256 "${CPM_LOCK_FILE}" _dgr_lock_hash)
    file(STRINGS "${_dgr_local_lock}" _dgr_stamp REGEX "^# lock-sha256: " LIMIT_COUNT 1)
    if("${_dgr_stamp}" STREQUAL "# lock-sha256: ${_dgr_lock_hash}")
        set(_dgr_lock "${_dgr_local_lock}")
        message(STATUS "csp_get_project: using ${_dgr_local_lock} (local overrides)")
    else()
        message(WARNING "csp_get_project: ${_dgr_local_lock} is stale (the lock changed); "
                "using the committed lock.  Run lock-deps.py sync --overrides to refresh it.")
    endif()
endif()
CPMUsePackageLock("${_dgr_lock}")

option(CSP_LINK_RELATIVE "Create relative symlinks (survive moving the tree)" ON)

# Legacy: lock files written by older versions recorded DOWNLOAD_ONLY inside the entries.
# This version only reads GIT_REPOSITORY and GIT_TAG from an entry, so this only protects
# plain (non-dsl) CPMAddPackage(NAME x) callers.  Safe to delete once locks are regenerated.
function(_dgr_strip_all_download_only)
    get_cmake_property(vars VARIABLES)
    foreach(var IN LISTS vars)
        if(var MATCHES "^CPM_DECLARATION_.+" AND NOT "${${var}}" STREQUAL "")
            set(decl "${${var}}")
            list(FIND decl DOWNLOAD_ONLY idx)
            if(NOT idx EQUAL -1)
                math(EXPR val_idx "${idx} + 1")
                list(REMOVE_AT decl ${idx} ${val_idx})
                set(${var} "${decl}" PARENT_SCOPE)
            endif()
        endif()
    endforeach()
endfunction()

_dgr_strip_all_download_only()

# Sets ${result} (in the caller) to TRUE if `dir` is a working git clone, else FALSE.
function(is_git_repo dir result)
    set(${result} FALSE PARENT_SCOPE)
    if(EXISTS "${dir}/.git")
        # checks if it's really a valid repo.
        execute_process(COMMAND git rev-parse --git-dir
                WORKING_DIRECTORY "${dir}"
                RESULT_VARIABLE rc OUTPUT_QUIET ERROR_QUIET)
        if(rc EQUAL 0)
            set(${result} TRUE PARENT_SCOPE)
        endif()
    endif()
endfunction()


# Keep `path` out of git's view.
#
# Top project's own tree (or no repo at all): add an entry to the .gitignore next to the
# path.  Nothing is fetched or checked out beneath the top project, so no pinned commit can
# collide with that file, and it travels with a clone so the ignores are visible.
#
# Inside ANY OTHER repo's working tree (a fetched dependency): append to that clone's
# .git/info/exclude instead, and never write a working-tree file there.  A .gitignore in a
# dependency may be tracked by the pinned commit, so writing it dirties the clone (which
# stops _dgr_follow_branch) and can abort a checkout.
#
# Caveat: an ignore entry prevents the clutter, not a collision.  If a pinned commit tracks
# a file at an ignored path, git overwrites our ignored file silently (our link or lock file
# vanishes), and the next configure recreates it.
#
# A trailing slash matches only directories, so links and plain files (the .lock files) get
# an entry without one.
function(git_ignore_entry path)
    get_filename_component(parent "${path}" DIRECTORY)
    get_filename_component(name "${path}" NAME)

    if(NOT IS_SYMLINK "${path}" AND IS_DIRECTORY "${path}")
        set(entry_name "${name}/")
    else()
        set(entry_name "${name}")
    endif()

    # which repo owns the directory the path sits in?
    set(owner_top "")
    if(IS_DIRECTORY "${parent}")
        execute_process(COMMAND git rev-parse --show-toplevel
                WORKING_DIRECTORY "${parent}"
                OUTPUT_VARIABLE owner_top OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE owner_rc ERROR_QUIET)
        if(NOT owner_rc EQUAL 0)
            set(owner_top "")
        endif()
    endif()

    get_filename_component(real_top_project "${CMAKE_SOURCE_DIR}" REALPATH)
    set(use_exclude FALSE)
    if(NOT "${owner_top}" STREQUAL "")
        get_filename_component(owner_top "${owner_top}" REALPATH)
        if(NOT owner_top STREQUAL real_top_project)
            set(use_exclude TRUE)
        endif()
    endif()

    if(use_exclude)
        # another repo's tree: its local exclude file, with the path relative to that repo
        execute_process(COMMAND git rev-parse --git-path info/exclude
                WORKING_DIRECTORY "${parent}"
                OUTPUT_VARIABLE exclude_file OUTPUT_STRIP_TRAILING_WHITESPACE
                RESULT_VARIABLE exclude_rc ERROR_QUIET)
        if(NOT exclude_rc EQUAL 0 OR "${exclude_file}" STREQUAL "")
            return()    # can't find it: touching nothing is better than dirtying the tree
        endif()
        # git prints this relative to the directory it ran in
        get_filename_component(exclude_file "${exclude_file}" ABSOLUTE BASE_DIR "${parent}")

        get_filename_component(real_parent "${parent}" REALPATH)
        file(RELATIVE_PATH rel_parent "${owner_top}" "${real_parent}")
        if("${rel_parent}" STREQUAL "")
            set(entry "/${entry_name}")
        else()
            set(entry "/${rel_parent}/${entry_name}")
        endif()

        get_filename_component(exclude_dir "${exclude_file}" DIRECTORY)
        file(MAKE_DIRECTORY "${exclude_dir}")
        set(lines "")
        if(EXISTS "${exclude_file}")
            file(STRINGS "${exclude_file}" lines)
        endif()
        if(NOT "${entry}" IN_LIST lines)
            file(APPEND "${exclude_file}" "${entry}\n")
        endif()
        return()
    endif()

    # the top project's own tree (or no repo at all): the .gitignore next to it
    set(gitignore "${parent}/.gitignore")
    set(entry "/${entry_name}")
    set(lines "")
    if(EXISTS "${gitignore}")
        file(STRINGS "${gitignore}" lines)
    endif()
    if(NOT "${entry}" IN_LIST lines)
        file(APPEND "${gitignore}" "${entry}\n")
    endif()
endfunction()


# Make `link` a symlink to `target`. No-op if they are already the same place.
function(make_symlink link target)
    get_filename_component(real_target "${target}" REALPATH)
    get_filename_component(real_link   "${link}"   REALPATH)
    if(real_link STREQUAL real_target)
        return()
    endif()

    if(IS_SYMLINK "${link}")                     # stale or dangling link: replace
        file(REMOVE "${link}")
    elseif(EXISTS "${link}")
        set(children "")
        if(IS_DIRECTORY "${link}")
            file(GLOB children LIST_DIRECTORIES true "${link}/*" "${link}/.*")
        endif()
        if(IS_DIRECTORY "${link}" AND NOT children)
            file(REMOVE_RECURSE "${link}")       # empty dir, e.g. uninitialised submodule
        else()
            message(FATAL_ERROR
                    "csp_get_project: cannot symlink ${link} -> ${target}: "
                    "path exists and is not an empty directory or symlink. "
                    "Remove it (or deinit the old submodule) and reconfigure.")
        endif()
    endif()

    get_filename_component(link_parent "${link}" DIRECTORY)
    file(MAKE_DIRECTORY "${link_parent}")

    #need real paths for link relativity:
    get_filename_component(real_parent "${link_parent}" REALPATH)
    get_filename_component(real_dest   "${target}"      REALPATH)

    if(CSP_LINK_RELATIVE)
        file(RELATIVE_PATH link_target "${real_parent}" "${real_dest}")
    else()
        set(link_target "${real_dest}")
    endif()

    file(CREATE_LINK "${link_target}" "${link}" SYMBOLIC RESULT rc)
    if(NOT "${rc}" STREQUAL "0")
        message(FATAL_ERROR
                "csp_get_project: failed to create symlink ${link} -> ${link_target}: ${rc}\n"
                "(On Windows this needs Developer Mode or elevated privileges.)")
    endif()
endfunction()

# Keep a branch-following clone current.  Only branch names are followed: SHA pins are
# FetchContent's job, and a tag gives no ls-remote match on refs/heads, so it's skipped.
# Every failure is a warning at most, so working offline still configures.
function(_dgr_follow_branch dir url tag)
    if("${tag}" STREQUAL "" OR "${tag}" MATCHES "^[0-9a-fA-F]+$")
        return()
    endif()
    is_git_repo("${dir}" ok)
    if(NOT ok)
        return()
    endif()

    # exact branch match; empty output means a tag, or we're offline
    execute_process(COMMAND git ls-remote "${url}" "refs/heads/${tag}"
            RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_QUIET OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT rc EQUAL 0 OR "${out}" STREQUAL "")
        return()
    endif()
    string(REGEX MATCH "^[0-9a-f]+" remote_sha "${out}")

    execute_process(COMMAND git rev-parse HEAD
            WORKING_DIRECTORY "${dir}" OUTPUT_VARIABLE head OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(head STREQUAL remote_sha)
        return()
    endif()

    # never clobber edits to tracked files
    execute_process(COMMAND git status --porcelain --untracked-files=no
            WORKING_DIRECTORY "${dir}" OUTPUT_VARIABLE dirty OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(dirty)
        message(WARNING "csp_get_project: ${dir} has local changes, not updating to ${tag}")
        return()
    endif()

    message(STATUS "csp_get_project: ${dir}: ${tag} moved ${head} -> ${remote_sha}")
    execute_process(COMMAND git fetch --quiet origin "refs/heads/${tag}"
            WORKING_DIRECTORY "${dir}" RESULT_VARIABLE rc)
    if(rc EQUAL 0)
        execute_process(COMMAND git checkout --quiet --detach FETCH_HEAD
                WORKING_DIRECTORY "${dir}" RESULT_VARIABLE rc)
    endif()
    if(NOT rc EQUAL 0)
        message(WARNING "csp_get_project: could not update ${dir} to ${tag}, leaving it as is")
    endif()
endfunction()


# _dsl_repo_impl(NAME REPO TAG DOWNLOAD_ONLY_MODE [DIR] CPM_ARGS)
#
# The real source (the "home") is always ${CSP_REPOS_DIR}/${NAME}, or the user's
# CPM_<NAME>_SOURCE (CMake variable or environment) if set.  It is returned in
# ${NAME}_SOURCE_DIR.
#
# DIR (or, if not given, CSP_<PROJECT_NAME>_REPOS_DIR}/${NAME} when that variable is set)
# is where the calling project wants the repo to appear.  If that is not the home,
# it becomes a symlink to the home.  Relative paths are relative to the calling
# CMakeLists.txt (CMAKE_CURRENT_SOURCE_DIR).
#
# CPM sees three names for one package:
#   ${NAME}        a facade.  Registered with CPM after the fetch, with the fetched
#                  directories stored, so a plain CPMAddPackage(NAME ${NAME}) elsewhere
#                  returns early with the right ${NAME}_SOURCE_DIR.  CPM never fetches it.
#                  This is the only one of the three recorded in the build's lock.
#   ${NAME}_FETCH  the DOWNLOAD_ONLY clone/update of ${home}.  Always DOWNLOAD_ONLY, always
#                  FORCE (CPM's override, declaration and find_package handling are bypassed;
#                  this file does them).  Never recorded: cpm_add_to_package_lock drops it.
#   ${NAME}_BUILD  the add_subdirectory (csp_add_project only).  Never recorded, same filter.
#
# Package identity is ${NAME}. A package-lock entry for ${NAME} overrides the
# call site's REPO and TAG (canonical_url / effective_tag) and is written to
# the build's lock entry.
#
# fetch_url is the local URL used to actually reach the repo (for example,
# using SSH instead of HTTPS locally) without changing what gets recorded in
# the lock file.

# Two phases:
#  1. FETCH (locked): the ${NAME}_FETCH clone/update of ${home}, plus symlink and
#     .gitignore / info/exclude upkeep.  Nothing here recurses into other dsl_* calls, so the lock
#     can never be re-entered.
#  2. ADD (unlocked, csp_add_project only): registered with CPM as ${NAME}_BUILD pointing
#     at the directory CPM actually fetched.  add_subdirectory recurses into the
#     dependency's own dsl_* calls here, with no lock held, so circular dependencies
#     work: CPM registers the name before add_subdirectory, so the cycle stops at its
#     "already added" return.  Lock recording is on throughout, so the dependency's
#     own packages, plain or dsl_*, reach the build's lock.
#
# OPTIONS: only csp_add_project applies them, and the first add wins.
function(_dsl_repo_impl NAME REPO TAG DOWNLOAD_ONLY_MODE)
    # where real sources live: only a cache value (-DCSP_REPOS_DIR=...) can move it
    if(DEFINED CACHE{CSP_REPOS_DIR})
        get_filename_component(store "$CACHE{CSP_REPOS_DIR}" ABSOLUTE BASE_DIR "${CMAKE_SOURCE_DIR}")
    else()
        set(store "${CMAKE_SOURCE_DIR}/deps")
    endif()

    # CPM's own handling is bypassed for ${NAME}_FETCH, so read the environment form of
    # the override here, as CPM would
    if(NOT DEFINED CPM_${NAME}_SOURCE AND DEFINED ENV{CPM_${NAME}_SOURCE})
        file(TO_CMAKE_PATH "$ENV{CPM_${NAME}_SOURCE}" CPM_${NAME}_SOURCE)
    endif()

    # where the real source lives: user override, else the one top-level store
    if(NOT "${CPM_${NAME}_SOURCE}" STREQUAL "")
        set(home "${CPM_${NAME}_SOURCE}")
        set(overridden TRUE)
    else()
        set(home "${store}/${NAME}")
        set(overridden FALSE)
    endif()

    # where the caller wants it to appear (a symlink unless it is the home)
    cmake_parse_arguments(PARSE_ARGV 4 _dgr "" "DIR" "")

    if(DEFINED _dgr_DIR)
        set(wanted "${_dgr_DIR}")
    elseif(DEFINED PROJECT_NAME AND DEFINED CSP_${PROJECT_NAME}_REPOS_DIR)
        set(wanted "${CSP_${PROJECT_NAME}_REPOS_DIR}/${NAME}")
    else()
        set(wanted "${home}")
    endif()

    # relative paths mean relative to the calling CMakeLists.txt
    get_filename_component(home   "${home}"   ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
    get_filename_component(wanted "${wanted}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

    foreach(arg IN LISTS _dgr_UNPARSED_ARGUMENTS)
        if(arg STREQUAL "SOURCE_DIR" OR arg STREQUAL "DOWNLOAD_ONLY"
                OR arg STREQUAL "NAME" OR arg STREQUAL "GIT_REPOSITORY"
                OR arg STREQUAL "GIT_TAG")
            message(FATAL_ERROR
                    "csp_get_project: Direct pass through of CPM ${arg} arg is not supported")
        endif()
    endforeach()

    # Handle the top-level project asked for by name.  It is already being configured
    # from CMAKE_SOURCE_DIR: nothing to fetch, and add_subdirectory on it would recurse.
    # Treat it as an already-added dependency: register it with CPM, link it where
    # the caller wants it.
    if(DEFINED CMAKE_PROJECT_NAME AND "${NAME}" STREQUAL "${CMAKE_PROJECT_NAME}")
        set(root_home "${CMAKE_SOURCE_DIR}")

        # `wanted` defaults to "where it already is", so a link is made only if DIR or
        # CSP_<PROJECT_NAME>_REPOS_DIR asked for one.
        if(NOT DEFINED _dgr_DIR AND NOT (DEFINED PROJECT_NAME
                AND DEFINED CSP_${PROJECT_NAME}_REPOS_DIR))
            set(wanted "${root_home}")
        endif()

        if(NOT wanted STREQUAL root_home)
            make_symlink("${wanted}" "${root_home}")
            git_ignore_entry("${wanted}")
        endif()

        if(NOT "${NAME}" IN_LIST CPM_PACKAGES)
            CPMRegisterPackage("${NAME}" "${CMAKE_PROJECT_VERSION}")
            cpm_store_fetch_properties("${NAME}" "${root_home}" "${CMAKE_BINARY_DIR}")
        endif()

        set(${NAME}_SOURCE_DIR "${root_home}" PARENT_SCOPE)
        set(${NAME}_BINARY_DIR "${CMAKE_BINARY_DIR}" PARENT_SCOPE)
        set(${NAME}_ADDED NO PARENT_SCOPE)
        set(CPM_LAST_PACKAGE_NAME "${NAME}" PARENT_SCOPE)
        return()
    endif()

    # Identity: a lock entry for NAME wins over the call (URL and tag).  Other fields of the
    # entry are not applied; the call's own extra args are.
    set(canonical_url "${REPO}")
    set(effective_tag "${TAG}")
    if(NOT "${CPM_DECLARATION_${NAME}}" STREQUAL "")
        cmake_parse_arguments(_dgr_decl "" "GIT_REPOSITORY;GIT_TAG" "" ${CPM_DECLARATION_${NAME}})
        if(NOT "${_dgr_decl_GIT_REPOSITORY}" STREQUAL "")
            set(canonical_url "${_dgr_decl_GIT_REPOSITORY}")
        endif()
        if(NOT "${_dgr_decl_GIT_TAG}" STREQUAL "")
            set(effective_tag "${_dgr_decl_GIT_TAG}")
        endif()
    endif()

    # Access: how we reach the repo.   This is the seam
    # for choosing a different transport (ssh) locally without touching what gets recorded.
    set(fetch_url "${canonical_url}")

    # ------------------------------------------------------------------
    # Phase 1: FETCH, under the cross-process lock
    # ------------------------------------------------------------------
    get_filename_component(_home_parent "${home}" DIRECTORY)
    get_filename_component(_home_name   "${home}" NAME)
    set(_lockfile "${_home_parent}/.${_home_name}.lock")

    # serialize across processes (parallel CLion profiles).  GUARD FUNCTION is a safety
    # net for the FATAL_ERROR paths; the normal path releases explicitly below.
    file(LOCK "${_lockfile}" GUARD FUNCTION TIMEOUT 300 RESULT_VARIABLE locked)
    if(NOT locked EQUAL 0)
        message(FATAL_ERROR "csp_get_project: timed out waiting for ${_lockfile}")
    endif()
    if(NOT overridden)
        git_ignore_entry("${_lockfile}")
    endif()

    # Lock recording is left on.  The _FETCH and _BUILD names are dropped by the
    # cpm_add_to_package_lock filter at the top of this file, and the entry for NAME is
    # written explicitly below.

    set(first_registration FALSE)
    if(NOT "${NAME}" IN_LIST CPM_PACKAGES)
        set(first_registration TRUE)
    endif()

    if(first_registration)
        if(overridden OR EXISTS "${home}/.developing")
            # user-supplied or in-development source: CPM must not touch it, so no
            # repo/tag is passed and nothing is cloned or updated
            CPMAddPackage(
                    NAME ${NAME}_FETCH
                    SOURCE_DIR "${home}"
                    DOWNLOAD_ONLY YES
                    FORCE YES)
        else()
            # anything else CPM manages, so it updates when the locks (shas) say to
            is_git_repo("${home}" valid_clone)
            if(valid_clone)
                # the lock may point at a different URL than last time (override toggled):
                # point origin at it so FetchContent fetches from the right place
                execute_process(COMMAND git remote get-url origin
                        WORKING_DIRECTORY "${home}"
                        OUTPUT_VARIABLE _dgr_cur_origin OUTPUT_STRIP_TRAILING_WHITESPACE
                        RESULT_VARIABLE _dgr_origin_rc ERROR_QUIET)
                if(NOT _dgr_origin_rc EQUAL 0)
                    execute_process(COMMAND git remote add origin "${fetch_url}"
                            WORKING_DIRECTORY "${home}")
                elseif(NOT "${_dgr_cur_origin}" STREQUAL "${fetch_url}")
                    message(STATUS "csp_get_project: ${NAME}: origin ${_dgr_cur_origin} -> ${fetch_url}")
                    execute_process(COMMAND git remote set-url origin "${fetch_url}"
                            WORKING_DIRECTORY "${home}")
                endif()
            else()
                # folder missing or unusable: drop this build dir's stale record, then clone
                if(DEFINED FETCHCONTENT_BASE_DIR)
                    set(_fc_base "${FETCHCONTENT_BASE_DIR}")
                else()
                    set(_fc_base "${CMAKE_BINARY_DIR}/_deps")
                endif()
                string(TOLOWER "${NAME}_fetch" _lower_fetch)
                file(REMOVE_RECURSE "${_fc_base}/${_lower_fetch}-subbuild")
            endif()

            CPMAddPackage(
                    NAME ${NAME}_FETCH
                    GIT_REPOSITORY ${fetch_url}
                    GIT_TAG ${effective_tag}
                    SOURCE_DIR "${home}"
                    DOWNLOAD_ONLY YES
                    FORCE YES        # skip CPM's override, declaration and find_package handling
                    ${_dgr_UNPARSED_ARGUMENTS})

            _dgr_follow_branch("${home}" "${fetch_url}" "${effective_tag}")
        endif()

        # the facade: NAME is now "added" as far as CPM and everyone else can tell
        CPMGetPackageVersion("${NAME}_FETCH" _fetch_version)
        CPMRegisterPackage("${NAME}" "${_fetch_version}")
        cpm_store_fetch_properties("${NAME}" "${${NAME}_FETCH_SOURCE_DIR}" "${${NAME}_FETCH_BINARY_DIR}")
        set(${NAME}_SOURCE_DIR "${${NAME}_FETCH_SOURCE_DIR}")
        set(${NAME}_BINARY_DIR "${${NAME}_FETCH_BINARY_DIR}")
        set(${NAME}_ADDED YES)

        # what CPM would have recorded for NAME: the identity, not the access URL
        if(CPM_PACKAGE_LOCK_ENABLED)
            cpm_add_to_package_lock(${NAME}
                    NAME ${NAME}
                    GIT_REPOSITORY ${canonical_url}
                    GIT_TAG ${effective_tag}
                    ${_dgr_UNPARSED_ARGUMENTS})
        endif()

        set_property(GLOBAL PROPERTY CSP_FETCHED_${NAME} TRUE)
    else()
        # already registered (by us earlier, or by a plain CPMAddPackage): reuse its record
        cpm_get_fetch_properties("${NAME}")
        set(${NAME}_ADDED NO)
    endif()

    if(EXISTS "${home}/.developing")
        message(WARNING "The override is set by the existence of ${home}/.developing\n Delete it to allow auto update." )
    endif()

    if(NOT overridden)
        git_ignore_entry("${home}")
    endif()

    if(NOT wanted STREQUAL home)
        make_symlink("${wanted}" "${home}")
        git_ignore_entry("${wanted}")
    endif()

    # Release now, before anything can recurse.
    file(LOCK "${_lockfile}" RELEASE)

    # ------------------------------------------------------------------
    # Phase 2: ADD, no lock held  (lock recording is on, as everywhere)
    # ------------------------------------------------------------------
    set(pkg "${NAME}")
    get_property(fetched GLOBAL PROPERTY CSP_FETCHED_${NAME})
    if(NOT DOWNLOAD_ONLY_MODE AND fetched)
        # Add what was actually fetched (override, local source)
        set(src "${${NAME}_SOURCE_DIR}")
        if(src STREQUAL "" OR NOT IS_DIRECTORY "${src}")
            message(WARNING "csp_add_project: nothing to add for ${NAME} (no source dir)")
        else()
            set(pkg "${NAME}_BUILD")

            # Pin the binary dir to the one phase 1 reported, so it is known before the
            # add starts (a cycle re-entering mid-add can't see CPM's own record yet).
            set(bin_args "")
            if(NOT "${${NAME}_BINARY_DIR}" STREQUAL "")
                set(bin_args BINARY_DIR "${${NAME}_BINARY_DIR}")
            endif()

            # CPM registers ${pkg} before add_subdirectory, so a cycle back to this name
            # hits CPM's "already added" return instead of recursing.  First add wins.
            CPMAddPackage(
                    NAME ${pkg}
                    SOURCE_DIR "${src}"
                    ${bin_args}
                    DOWNLOAD_ONLY NO
                    FORCE YES        # skip CPM's find_package(${pkg}) lookup
                    ${_dgr_UNPARSED_ARGUMENTS})
            if(${pkg}_ADDED)
                # restore the find_package(NAME) redirect that a plain add would make
                cpm_create_module_file(${NAME})
            endif()
        endif()
    endif()

    # Keep phase 1's values unless phase 2 has real ones (empty inside a cycle).
    if(NOT pkg STREQUAL NAME)
        foreach(var SOURCE_DIR BINARY_DIR)
            if(NOT "${${pkg}_${var}}" STREQUAL "")
                set(${NAME}_${var} "${${pkg}_${var}}")
            endif()
        endforeach()
        set(${NAME}_ADDED "${${pkg}_ADDED}")
    endif()

    # pass results to the caller under the plain name
    foreach(var SOURCE_DIR BINARY_DIR ADDED)
        set(${NAME}_${var} "${${NAME}_${var}}" PARENT_SCOPE)
    endforeach()
    set(CPM_LAST_PACKAGE_NAME "${NAME}" PARENT_SCOPE)
endfunction()

# Export some variables to caller:
macro(_csp_export_results NAME)
    foreach(_v SOURCE_DIR BINARY_DIR ADDED)
        set(${NAME}_${_v} "${${NAME}_${_v}}" PARENT_SCOPE)
    endforeach()
    set(CPM_LAST_PACKAGE_NAME "${CPM_LAST_PACKAGE_NAME}" PARENT_SCOPE)
    # later: also forward whatever the subproject set (see below)
endmacro()


# DOWNLOAD_ONLY mode: fetch only, no add_subdirectory, any OPTIONS are not applied
function(csp_get_project NAME REPO TAG)
    _dsl_repo_impl("${NAME}" "${REPO}" "${TAG}" YES ${ARGN})
    _csp_export_results("${NAME}")
endfunction()


# Fetch and add targets into the build (no DOWNLOAD_ONLY YES)
function(csp_add_project NAME REPO TAG)
    _dsl_repo_impl("${NAME}" "${REPO}" "${TAG}" NO ${ARGN})
    _csp_export_results("${NAME}")
endfunction()

#backward compatibility shims:

function(dsl_get_repo NAME)
    message(AUTHOR_WARNING "dsl_get_repo is now csp_get_project")
    csp_get_project("${NAME}" ${ARGN})
    _csp_export_results("${NAME}")
endfunction()

function(dsl_add_repo NAME)
    message(AUTHOR_WARNING "dsl_add_repo is now csp_add_project")
    csp_add_project("${NAME}" ${ARGN})
    _csp_export_results("${NAME}")
endfunction()