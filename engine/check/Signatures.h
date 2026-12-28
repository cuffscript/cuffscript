#pragma once

#include "../interpreter/Value.h"
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>

namespace cuff
{

    // The types a value may have: one bit for each ValueType.
    using Kinds = uint16_t;

    constexpr Kinds kindBit(ValueType t) { return static_cast<Kinds>(1u << static_cast<unsigned>(t)); }

    constexpr Kinds kEmptyKind = kindBit(ValueType::Empty);
    constexpr Kinds kNumberKind = kindBit(ValueType::Number);
    constexpr Kinds kBooleanKind = kindBit(ValueType::Boolean);
    constexpr Kinds kStrKind = kindBit(ValueType::Str);
    constexpr Kinds kListKind = kindBit(ValueType::List);
    constexpr Kinds kMapKind = kindBit(ValueType::Map);
    constexpr Kinds kMatchKind = kindBit(ValueType::Match);
    constexpr Kinds kPatternKind = kindBit(ValueType::Pattern);
    constexpr Kinds kObjectKind = kindBit(ValueType::Object);
    constexpr Kinds kAnyKind = static_cast<Kinds>((1u << (static_cast<unsigned>(ValueType::Object) + 1)) - 1);

    // What a library function takes and gives, for the check before a run (Checker.h). `types` has a word for the result
    // and one for each parameter, and the letters of a word are the types that are possible there: e empty, n number,
    // b boolean, s str, l list, m map, t match, p pattern, o object, a any. A word that starts with `?` is a parameter
    // that can be left out; `*` ends a last one that can be given any number of times, or never.
    //
    // A function that is not in the table is not checked. tests/unit/check_test.cpp calls every function with every type
    // and every number of arguments, and fails when the table refuses something that the function takes.
    struct Signature
    {
        const char *name;
        const char *library; // "" for one that is always available
        const char *types;
    };

    // In the order of the names.
    inline constexpr Signature kSignatures[] = {
        {"args", "", "l"},
        {"assert", "", "e a ?s"},
        {"contains", "", "b slm a"},
        {"copy", "", "lmo lmo"},
        {"count", "", "n s p"},
        {"csv_parse", "csv", "l s ?s"},
        {"csv_parse_records", "csv", "l s ?s"},
        {"csv_write", "csv", "s l ?s"},
        {"csv_write_records", "csv", "s l ?s"},
        {"datetime_format", "datetime", "s n s ?n"},
        {"datetime_make", "datetime", "ne n n n ?n ?n ?n ?n"},
        {"datetime_offset", "datetime", "n ?n"},
        {"datetime_parse", "datetime", "ne s s ?n"},
        {"datetime_parts", "datetime", "m n ?n"},
        {"exit", "", "a ?n"},
        {"file_add", "filesystem", "b s s"},
        {"file_copy", "filesystem", "b s s"},
        {"file_exist", "filesystem", "b s"},
        {"file_isdir", "filesystem", "b s"},
        {"file_list", "filesystem", "le s"},
        {"file_makedir", "filesystem", "b s"},
        {"file_move", "filesystem", "b s s"},
        {"file_read", "filesystem", "se s"},
        {"file_readlines", "filesystem", "le s"},
        {"file_remove", "filesystem", "b s"},
        {"file_removedir", "filesystem", "b s"},
        {"file_size", "filesystem", "ne s"},
        {"file_write", "filesystem", "b s s"},
        {"find", "", "se s p"},
        {"find_all", "", "l s p"},
        {"from_json", "json", "a s"},
        {"hash_base64_decode", "hash", "s s"},
        {"hash_base64_encode", "hash", "s sl"},
        {"hash_base64url_decode", "hash", "s s"},
        {"hash_base64url_encode", "hash", "s sl"},
        {"hash_crc32", "hash", "s sl"},
        {"hash_equal", "hash", "b sl sl"},
        {"hash_from_bytes", "hash", "s l"},
        {"hash_hex_decode", "hash", "s s"},
        {"hash_hex_encode", "hash", "s sl"},
        {"hash_hmac_sha256", "hash", "s sl sl"},
        {"hash_hmac_sha512", "hash", "s sl sl"},
        {"hash_md5", "hash", "s sl"},
        {"hash_pbkdf2_sha256", "hash", "s sl sl n ?n"},
        {"hash_sha1", "hash", "s sl"},
        {"hash_sha256", "hash", "s sl"},
        {"hash_sha512", "hash", "s sl"},
        {"hash_to_bytes", "hash", "l s"},
        {"hash_url_decode", "hash", "s s"},
        {"hash_url_encode", "hash", "s sl"},
        {"hw_analog", "hardware", "n n"},
        {"hw_battery", "hardware", "m"},
        {"hw_beep", "hardware", "e ?n ?n"},
        {"hw_button", "hardware", "b n"},
        {"hw_led", "hardware", "e n b"},
        {"hw_pin", "hardware", "be n ?b"},
        {"hw_pwm", "hardware", "e n n"},
        {"hw_screen_text", "hardware", "e n s"},
        {"hw_sensor", "hardware", "n s"},
        {"hw_serial", "hardware", "se ?s"},
        {"hw_supports", "hardware", "b s"},
        {"index_of", "", "ne sl a"},
        {"input", "", "s ?s"},
        {"length", "", "n slm"},
        {"list_average", "list", "n l"},
        {"list_flatten", "list", "l l"},
        {"list_join", "list", "s l s"},
        {"list_range", "list", "l n n ?n"},
        {"list_reverse", "list", "l l"},
        {"list_sort", "list", "l l"},
        {"list_sort_by", "list", "l l sn"},
        {"list_sum", "list", "n l"},
        {"list_unique", "list", "l l"},
        {"map_entries", "map", "l m"},
        {"map_has_key", "map", "b m s"},
        {"map_keys", "map", "l m"},
        {"map_merge", "map", "m m m"},
        {"map_values", "map", "l m"},
        {"match", "", "te s p"},
        {"math_abs", "math", "n n"},
        {"math_acos", "math", "n n"},
        {"math_asin", "math", "n n"},
        {"math_atan", "math", "n n"},
        {"math_atan2", "math", "n n n"},
        {"math_bit_and", "math", "n n n n*"},
        {"math_bit_not", "math", "n n n"},
        {"math_bit_or", "math", "n n n n*"},
        {"math_bit_shl", "math", "n n n"},
        {"math_bit_shr", "math", "n n n"},
        {"math_bit_test", "math", "b n n"},
        {"math_bit_xor", "math", "n n n n*"},
        {"math_ceil", "math", "n n"},
        {"math_clamp", "math", "n n n n"},
        {"math_cos", "math", "n n"},
        {"math_e", "math", "n"},
        {"math_exp", "math", "n n"},
        {"math_floor", "math", "n n"},
        {"math_from_base", "math", "n s n"},
        {"math_log", "math", "n n ?n"},
        {"math_log10", "math", "n n"},
        {"math_log2", "math", "n n"},
        {"math_max", "math", "n nl n*"},
        {"math_min", "math", "n nl n*"},
        {"math_mod", "math", "n n n"},
        {"math_pi", "math", "n"},
        {"math_pow", "math", "n n n"},
        {"math_round", "math", "n n ?n"},
        {"math_sign", "math", "n n"},
        {"math_sin", "math", "n n"},
        {"math_sqrt", "math", "n n"},
        {"math_tan", "math", "n n"},
        {"math_to_base", "math", "s n n ?n"},
        {"math_to_fixed", "math", "s n n"},
        {"math_trunc", "math", "n n"},
        {"network_get", "network", "m s"},
        {"network_post", "network", "m s s ?s"},
        {"network_request", "network", "m s s ?m ?s"},
        {"pack_decode", "pack", "a sl sl ?n"},
        {"pack_encode", "pack", "s sl a"},
        {"pack_length", "pack", "n sl"},
        {"pack_size", "pack", "n sl"},
        {"path_basename", "path", "s s"},
        {"path_dirname", "path", "s s"},
        {"path_extension", "path", "s s"},
        {"path_is_absolute", "path", "b s"},
        {"path_join", "path", "s s s*"},
        {"path_normalize", "path", "s s"},
        {"path_relative", "path", "s s s"},
        {"path_split", "path", "l s"},
        {"path_stem", "path", "s s"},
        {"path_with_extension", "path", "s s s"},
        {"pattern", "", "p s ?s"},
        {"print", "", "e a*"},
        {"print_error", "", "e a*"},
        {"random_choice", "random", "a l"},
        {"random_float", "random", "n"},
        {"random_int", "random", "n n n"},
        {"random_seed", "random", "e n"},
        {"random_shuffle", "random", "l l"},
        {"replace", "", "s s p s"},
        {"replace_all", "", "s s p s"},
        {"split", "", "l s p"},
        {"str_char_code", "string", "n s"},
        {"str_ends_with", "string", "b s s"},
        {"str_from_char_code", "string", "s n"},
        {"str_lower", "string", "s s"},
        {"str_pad_left", "string", "s s n ?s"},
        {"str_pad_right", "string", "s s n ?s"},
        {"str_repeat", "string", "s s n"},
        {"str_starts_with", "string", "b s s"},
        {"str_trim", "string", "s s"},
        {"str_trim_end", "string", "s s"},
        {"str_trim_start", "string", "s s"},
        {"str_upper", "string", "s s"},
        {"task_done", "", "b o"},
        {"time_now", "time", "n"},
        {"time_sleep", "time", "e n"},
        {"time_timestamp", "time", "n"},
        {"to_boolean", "", "b a"},
        {"to_json", "json", "s enbslmo ?n"},
        {"to_number", "", "n nbs"},
        {"to_str", "", "s a"},
        {"type_of", "", "s a"},
    };

    inline const Signature *signatureOf(const char *name)
    {
        const Signature *at = std::lower_bound(std::begin(kSignatures), std::end(kSignatures), name,
                                               [](const Signature &s, const char *n) { return std::strcmp(s.name, n) < 0; });
        return at != std::end(kSignatures) && std::strcmp(at->name, name) == 0 ? at : nullptr;
    }

    // Reads the words of Signature::types one after the other: the result first, then the parameters.
    class SignatureReader
    {
    public:
        explicit SignatureReader(const Signature &s) : at_(s.types) { next(); }

        Kinds kinds = 0;
        bool optional = false;
        bool repeated = false;

        // False when there is no other word.
        bool next()
        {
            while (*at_ == ' ')
                ++at_;
            if (*at_ == '\0')
                return false;
            kinds = 0;
            optional = *at_ == '?';
            repeated = false;
            for (at_ += optional ? 1 : 0; *at_ != '\0' && *at_ != ' '; ++at_)
                kinds = static_cast<Kinds>(kinds | kindsOf(*at_));
            return true;
        }

    private:
        const char *at_;

        Kinds kindsOf(char letter)
        {
            switch (letter)
            {
            case 'e': return kEmptyKind;
            case 'n': return kNumberKind;
            case 'b': return kBooleanKind;
            case 's': return kStrKind;
            case 'l': return kListKind;
            case 'm': return kMapKind;
            case 't': return kMatchKind;
            case 'p': return kPatternKind;
            case 'o': return kObjectKind;
            case '*':
                repeated = true;
                return 0;
            default: return kAnyKind;
            }
        }
    };

}
