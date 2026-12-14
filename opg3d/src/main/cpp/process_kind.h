#pragma once

// Which of the game's processes this is, from /proc/self/cmdline. No operating
// system calls here, so that the PC tests can cover it.

#include <string>

namespace process_kind {

enum class Kind {
    main,     // the package name
    helper,   // the package name, a colon and more
    unknown,  // anything else, or it could not be read
};

// `read_ok`: the whole of cmdline was read into `raw`.
inline Kind classify(bool read_ok, const std::string& raw, const std::string& package) {
    if (!read_ok) return Kind::unknown;
    const std::string name = raw.substr(0, raw.find('\0'));
    if (name == package) return Kind::main;
    const std::string prefix = package + ":";
    if (name.size() > prefix.size() && name.compare(0, prefix.size(), prefix) == 0) {
        return Kind::helper;
    }
    return Kind::unknown;
}

// May this process go on towards Unity? Only Unity's loader loads this library, so
// a helper that does nothing with Unity never gets here; one that does is checked
// like the main process and ended only if the profile is not ready.
template <typename Check>
bool may_start(Kind kind, Check&& profile_ready) {
    return kind != Kind::unknown && profile_ready();
}

} // namespace process_kind
