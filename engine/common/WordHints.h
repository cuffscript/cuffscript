#pragma once

#include "Attributes.h"
#include <string>

namespace cuff
{

    // What to write in CuffScript for a word that other languages have: the hint of the error that the word leads to, wherever
    // it stands (a statement, a type, a value, a function, a method). Null for any other word. `variable`: it stands where a
    // variable does. Most of the words are then a name whose declaration was forgotten, and have no hint.
    CUFF_COLD inline const char *hintForWord(const std::string &word, bool variable = false)
    {
        static const struct
        {
            const char *words; // separated by spaces, with one at each end
            const char *hint;
            bool alone = false; // written by itself, like a variable
        } table[] = {
            {" for foreach ", "a loop is written `loop repeat number i = 1 ~ 10 do:` or `loop each any x in xs do:`"},
            {" while until ", "a loop is written `loop while condition do:`"},
            {" elif elsif elseif ", "write `else if condition do:`"},
            {" def function fn fun fnc ", "a function is written `func name(number a) do:`, with the type it returns before the name if it has one"},
            {" try catch except finally ", "write `or_else do: ... end` after the statement that may fail"},
            {" throw raise panic ", "raise an error with `fail \"message\"`"},
            {" break ", "`stop` ends a loop", true},
            {" continue pass ", "`skip` goes on with the next pass of a loop, and a block may be empty: `do: end`", true},
            {" import include require from using ", "a library is loaded with `use DLC:math`, a file with `use name from ./folder`"},
            {" const final let var val dim auto ", "a declaration starts with its type: `number x = 1`, or `constant number X = 1`"},
            {" new ", "an object is made by calling its class: `Name()`"},
            {" null nil None NULL undefined void ", "the value that stands for nothing, and its type, are `empty`", true},
            {" True TRUE False FALSE ", "write `true` and `false`", true},
            {" this ", "inside a method the object is `self`", true},
            {" print echo puts println printf ", "write with `print(...)`, in parentheses"},
            {" int integer float double long num Number ", "every number is of the type `number`; to_number(x) reads one from text"},
            {" string char text String ", "text is of the type `str`; to_str(x) gives the text of any value"},
            {" bool Boolean ", "the type is `boolean`"},
            {" array vector tuple Array List ", "the type is `list`"},
            {" dict Map Dict ", "the type is `map`"},
            {" len size strlen ", "the size of a str, a list or a map is `length(x)`"},
            {" append push ", "write `add value to list`"},
            {" pop delete del erase ", "write `remove at -1 from list`, `remove value from list` or `remove \"key\" from map`"},
        };
        const std::string wanted = " " + word + " ";
        for (const auto &entry : table)
            if ((entry.alone || !variable) && std::string(entry.words).find(wanted) != std::string::npos)
                return entry.hint;
        return nullptr;
    }

}
