#pragma once

namespace cuff
{

    // The version of CuffScript. It is set in VERSION.txt at the root of the repository; sync-version.py copies it here, so
    // that the engine needs nothing outside engine/, and tools/docs.py checks that the two agree.
    constexpr const char *kVersion = "6.11.3";

    namespace detail
    {
        // Part `index` (0, 1 or 2) of a version written MAJOR.MINOR.PATCH, or -1 when it is not written so.
        constexpr int versionPart(const char *text, int index)
        {
            int part = 0;
            int value = -1;
            for (const char *p = text;; ++p)
            {
                if (*p >= '0' && *p <= '9')
                    value = (value < 0 ? 0 : value * 10) + (*p - '0');
                else if ((*p == '.' || *p == '\0') && value >= 0)
                {
                    if (part == index)
                        return (index == 2) == (*p == '\0') ? value : -1;
                    if (*p == '\0')
                        return -1;
                    ++part;
                    value = -1;
                }
                else
                    return -1;
            }
        }
    } // namespace detail

    constexpr int kVersionMajor = detail::versionPart(kVersion, 0);
    constexpr int kVersionMinor = detail::versionPart(kVersion, 1);
    constexpr int kVersionPatch = detail::versionPart(kVersion, 2);
    static_assert(kVersionMajor >= 0 && kVersionMinor >= 0 && kVersionPatch >= 0, "kVersion is MAJOR.MINOR.PATCH");

} // namespace cuff
