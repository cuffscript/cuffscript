#pragma once

#include "../interpreter/Value.h"
#include <vector>

namespace cuff
{

    // The kinds of value a built-in method can be called on.
    enum Receiver : unsigned
    {
        RecvStr = 1u << 0,
        RecvList = 1u << 1,
        RecvMap = 1u << 2,
        RecvNumber = 1u << 3,
        RecvBoolean = 1u << 4,
        RecvEmpty = 1u << 5,
        RecvMatch = 1u << 6,
        RecvPattern = 1u << 7,
        RecvObject = 1u << 8,
        RecvAny = (1u << 9) - 1,
        RecvTask = 1u << 9, // an object that is a task: not one of "any" value
    };

    inline unsigned receiverBit(ValueType t)
    {
        switch (t)
        {
        case ValueType::Str:
            return RecvStr;
        case ValueType::List:
            return RecvList;
        case ValueType::Map:
            return RecvMap;
        case ValueType::Number:
            return RecvNumber;
        case ValueType::Boolean:
            return RecvBoolean;
        case ValueType::Empty:
            return RecvEmpty;
        case ValueType::Match:
            return RecvMatch;
        case ValueType::Pattern:
            return RecvPattern;
        case ValueType::Object:
            return RecvObject;
        }
        return 0;
    }

    // `value.method(args)` on a built-in value runs `function(value, args)`. `library` is the `use DLC:` library the
    // function comes from, or empty when it is always available. This is the one list of built-in methods: the
    // function index in the documentation and the "undefined method" hints are produced from it.
    struct MethodEntry
    {
        const char *method;
        const char *function;
        unsigned receivers;
        const char *library;
    };

    inline const std::vector<MethodEntry> &methodTable()
    {
        static const std::vector<MethodEntry> table = {
            // always available
            {"find", "find", RecvStr, ""},
            {"find_all", "find_all", RecvStr, ""},
            {"match", "match", RecvStr, ""},
            {"replace", "replace", RecvStr, ""},
            {"replace_all", "replace_all", RecvStr, ""},
            {"split", "split", RecvStr, ""},
            {"count", "count", RecvStr, ""},
            {"copy", "copy", RecvList | RecvMap | RecvObject, ""},
            {"to_str", "to_str", RecvAny, ""},
            {"to_number", "to_number", RecvAny, ""},
            {"to_boolean", "to_boolean", RecvAny, ""},
            {"type_of", "type_of", RecvAny, ""},
            {"length", "length", RecvStr | RecvList | RecvMap, ""},
            {"contains", "contains", RecvStr | RecvList | RecvMap, ""},
            {"index_of", "index_of", RecvStr | RecvList, ""},
            {"done", "task_done", RecvTask, ""},

            // DLC:string
            {"upper", "str_upper", RecvStr, "string"},
            {"lower", "str_lower", RecvStr, "string"},
            {"trim", "str_trim", RecvStr, "string"},
            {"trim_start", "str_trim_start", RecvStr, "string"},
            {"trim_end", "str_trim_end", RecvStr, "string"},
            {"starts_with", "str_starts_with", RecvStr, "string"},
            {"ends_with", "str_ends_with", RecvStr, "string"},
            {"repeat", "str_repeat", RecvStr, "string"},
            {"pad_left", "str_pad_left", RecvStr, "string"},
            {"pad_right", "str_pad_right", RecvStr, "string"},
            {"char_code", "str_char_code", RecvStr, "string"},
            {"from_char_code", "str_from_char_code", RecvNumber, "string"},

            // DLC:list
            {"sort", "list_sort", RecvList, "list"},
            {"sort_by", "list_sort_by", RecvList, "list"},
            {"reverse", "list_reverse", RecvList, "list"},
            {"join", "list_join", RecvList, "list"},
            {"unique", "list_unique", RecvList, "list"},
            {"sum", "list_sum", RecvList, "list"},
            {"average", "list_average", RecvList, "list"},
            {"flatten", "list_flatten", RecvList, "list"},

            // DLC:map
            {"keys", "map_keys", RecvMap, "map"},
            {"values", "map_values", RecvMap, "map"},
            {"has_key", "map_has_key", RecvMap, "map"},
            {"entries", "map_entries", RecvMap, "map"},
            {"merge", "map_merge", RecvMap, "map"},

            // DLC:math
            {"sqrt", "math_sqrt", RecvNumber, "math"},
            {"abs", "math_abs", RecvNumber, "math"},
            {"pow", "math_pow", RecvNumber, "math"},
            {"round", "math_round", RecvNumber, "math"},
            {"to_fixed", "math_to_fixed", RecvNumber, "math"},
            {"floor", "math_floor", RecvNumber, "math"},
            {"ceil", "math_ceil", RecvNumber, "math"},
            {"trunc", "math_trunc", RecvNumber, "math"},
            {"sign", "math_sign", RecvNumber, "math"},
            {"clamp", "math_clamp", RecvNumber, "math"},
            {"mod", "math_mod", RecvNumber, "math"},
            {"log", "math_log", RecvNumber, "math"},
            {"log10", "math_log10", RecvNumber, "math"},
            {"log2", "math_log2", RecvNumber, "math"},
            {"exp", "math_exp", RecvNumber, "math"},
            {"sin", "math_sin", RecvNumber, "math"},
            {"cos", "math_cos", RecvNumber, "math"},
            {"tan", "math_tan", RecvNumber, "math"},
            {"asin", "math_asin", RecvNumber, "math"},
            {"acos", "math_acos", RecvNumber, "math"},
            {"atan", "math_atan", RecvNumber, "math"},
            {"atan2", "math_atan2", RecvNumber, "math"},
            {"bit_and", "math_bit_and", RecvNumber, "math"},
            {"bit_or", "math_bit_or", RecvNumber, "math"},
            {"bit_xor", "math_bit_xor", RecvNumber, "math"},
            {"bit_not", "math_bit_not", RecvNumber, "math"},
            {"bit_shl", "math_bit_shl", RecvNumber, "math"},
            {"bit_shr", "math_bit_shr", RecvNumber, "math"},
            {"bit_test", "math_bit_test", RecvNumber, "math"},
            {"to_base", "math_to_base", RecvNumber, "math"},
            {"from_base", "math_from_base", RecvStr, "math"},

            // DLC:json
            {"to_json", "to_json", RecvAny, "json"},
            {"from_json", "from_json", RecvStr, "json"},
        };
        return table;
    }

}
