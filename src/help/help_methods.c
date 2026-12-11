/* help text: methods of str, list, tuple, dict and set. One sentence on what the method
 * does (it is shown in lists), plus a short `nya> ` example when the result isn't obvious. The
 * examples are checked by `nyathon --help-examples`. */
#include "help.h"

const HelpEntry help_methods[] = {
    /* ---- str ---- */
    {"str.upper", "str.upper()",
     "Returns a copy of the text with every English letter in capitals.\n"
     "\n"
     "The original text is not changed (a str never changes). Only the\n"
     "English letters a-z are converted; accented and other letters stay\n"
     "as they were, so \"caf\xc3\xa9\".upper() is \"CAF\xc3\xa9\".\n"
     "\n"
     "nya> \"Mochi\".upper()\n"
     "\"MOCHI\""},

    {"str.lower", "str.lower()",
     "Returns a copy with every English letter written in small letters.\n"
     "\n"
     "Only the letters a-z change; accented and other letters stay as they\n"
     "were.\n"
     "\n"
     "nya> \"Mochi LOVES Fish\".lower()\n"
     "\"mochi loves fish\""},

    {"str.title", "str.title()",
     "Returns a copy where each word starts with a capital letter.\n"
     "\n"
     "Only the English letters a-z change case.\n"
     "\n"
     "nya> \"the sleepy cat\".title()\n"
     "\"The Sleepy Cat\""},

    {"str.capitalize", "str.capitalize()",
     "Returns a copy with the first letter a capital and the rest small.\n"
     "\n"
     "Only the English letters a-z change case.\n"
     "\n"
     "nya> \"mOCHI the cat\".capitalize()\n"
     "\"Mochi the cat\""},

    {"str.swapcase", "str.swapcase()",
     "Returns a copy where capitals become small and small become capitals.\n"
     "\n"
     "Only the English letters a-z change case.\n"
     "\n"
     "nya> \"Mochi\".swapcase()\n"
     "\"mOCHI\""},

    {"str.trim", "str.trim()",
     "Returns a copy with the spaces, tabs and new lines cut off both ends.\n"
     "\n"
     "Spaces in the middle stay.\n"
     "\n"
     "nya> \"  hi there  \".trim()\n"
     "\"hi there\""},

    {"str.trim_start", "str.trim_start()",
     "Returns a copy with the spaces, tabs and new lines cut off the start.\n"
     "\n"
     "nya> \"  hi  \".trim_start()\n"
     "\"hi  \""},

    {"str.trim_end", "str.trim_end()",
     "Returns a copy with the spaces, tabs and new lines cut off the end.\n"
     "\n"
     "nya> \"  hi  \".trim_end()\n"
     "\"  hi\""},

    {"str.split", "str.split(sep=void, max=-1)",
     "Cuts the text into a list of pieces.\n"
     "\n"
     "With no sep it cuts at every run of spaces, tabs and new lines and\n"
     "drops empty pieces. With a sep it cuts at each sep and keeps empty\n"
     "pieces. max is the most cuts to make (the rest stays in the last\n"
     "piece). An empty sep is a ValueError: split() needs a separator that\n"
     "isn't empty.\n"
     "\n"
     "nya> \"a  b c\".split()\n"
     "[\"a\", \"b\", \"c\"]\n"
     "nya> \"1,2,,3\".split(\",\")\n"
     "[\"1\", \"2\", \"\", \"3\"]\n"
     "nya> \"a-b-c\".split(\"-\", 1)\n"
     "[\"a\", \"b-c\"]"},

    {"str.lines", "str.lines()",
     "Cuts the text into a list with one piece for each line.\n"
     "\n"
     "The new line characters are removed.\n"
     "\n"
     "nya> \"one\\ntwo\\nthree\".lines()\n"
     "[\"one\", \"two\", \"three\"]"},

    {"str.join", "str.join(items)",
     "Glues the items together into one text, with this text between them.\n"
     "\n"
     "items can be any list, tuple, set or range. Items that are not text\n"
     "are turned into text first.\n"
     "\n"
     "nya> \", \".join([\"red\", \"green\", \"blue\"])\n"
     "\"red, green, blue\"\n"
     "nya> \"-\".join([1, 2, 3])\n"
     "\"1-2-3\""},

    {"str.replace", "str.replace(old, new, count=-1)",
     "Returns a copy with every old piece of text swapped for new.\n"
     "\n"
     "count is the most swaps to make (by default all of them). An empty\n"
     "old is a ValueError: replace() needs something to look for that\n"
     "isn't empty.\n"
     "\n"
     "nya> \"cat sat on a mat\".replace(\"at\", \"og\")\n"
     "\"cog sog on a mog\"\n"
     "nya> \"cat sat on a mat\".replace(\"at\", \"og\", 1)\n"
     "\"cog sat on a mat\""},

    {"str.find", "str.find(text)",
     "Returns the position where text first appears, or -1 if it does not.\n"
     "\n"
     "Positions count from 0.\n"
     "\n"
     "nya> \"banana\".find(\"na\")\n"
     "2\n"
     "nya> \"banana\".find(\"x\")\n"
     "-1"},

    {"str.rfind", "str.rfind(text)",
     "Returns the position where text last appears, or -1 if it does not.\n"
     "\n"
     "nya> \"banana\".rfind(\"na\")\n"
     "4"},

    {"str.count", "str.count(text)",
     "Counts how many times text appears, without overlapping.\n"
     "\n"
     "nya> \"banana\".count(\"an\")\n"
     "2\n"
     "nya> \"aaaa\".count(\"aa\")\n"
     "2"},

    {"str.contains", "str.contains(text)",
     "Tells whether text appears anywhere in the text (awake or asleep).\n"
     "\n"
     "nya> \"hello world\".contains(\"o w\")\n"
     "awake\n"
     "nya> \"hello\".contains(\"z\")\n"
     "asleep"},

    {"str.starts_with", "str.starts_with(prefix)",
     "Tells whether the text begins with prefix (awake or asleep).\n"
     "\n"
     "nya> \"mochi\".starts_with(\"mo\")\n"
     "awake\n"
     "nya> \"mochi\".starts_with(\"chi\")\n"
     "asleep"},

    {"str.ends_with", "str.ends_with(suffix)",
     "Tells whether the text ends with suffix (awake or asleep).\n"
     "\n"
     "nya> \"photo.png\".ends_with(\".png\")\n"
     "awake"},

    {"str.is_digit", "str.is_digit()",
     "Tells whether the text is not empty and has only the digits 0-9.\n"
     "\n"
     "nya> \"2024\".is_digit()\n"
     "awake\n"
     "nya> \"20.5\".is_digit()\n"
     "asleep\n"
     "nya> \"\".is_digit()\n"
     "asleep"},

    {"str.is_alpha", "str.is_alpha()",
     "Tells whether the text is not empty and has only letters.\n"
     "\n"
     "Accented and non-English characters count as letters too.\n"
     "\n"
     "nya> \"meow\".is_alpha()\n"
     "awake\n"
     "nya> \"meow2\".is_alpha()\n"
     "asleep"},

    {"str.is_alnum", "str.is_alnum()",
     "Tells whether the text is not empty and has only letters and digits.\n"
     "\n"
     "Accented and non-English characters count as letters too.\n"
     "\n"
     "nya> \"cat9\".is_alnum()\n"
     "awake\n"
     "nya> \"cat 9\".is_alnum()\n"
     "asleep"},

    {"str.is_space", "str.is_space()",
     "Tells whether the text is not empty and has only spaces, tabs and new\n"
     "lines.\n"
     "\n"
     "nya> \"   \".is_space()\n"
     "awake\n"
     "nya> \"\".is_space()\n"
     "asleep"},

    {"str.is_upper", "str.is_upper()",
     "Tells whether the text has at least one letter and no small letters.\n"
     "\n"
     "nya> \"MEOW 2\".is_upper()\n"
     "awake\n"
     "nya> \"Meow\".is_upper()\n"
     "asleep"},

    {"str.is_lower", "str.is_lower()",
     "Tells whether it has at least one letter and no capital letters.\n"
     "\n"
     "nya> \"meow 2\".is_lower()\n"
     "awake\n"
     "nya> \"Meow\".is_lower()\n"
     "asleep"},

    {"str.pad_left", "str.pad_left(width, fill=\" \")",
     "Adds fill characters on the left until the text is width characters\n"
     "long.\n"
     "\n"
     "fill must be exactly one character. A text that is long enough\n"
     "is returned unchanged.\n"
     "\n"
     "nya> \"7\".pad_left(3, \"0\")\n"
     "\"007\""},

    {"str.pad_right", "str.pad_right(width, fill=\" \")",
     "Adds fill characters on the right until the text is width characters\n"
     "long.\n"
     "\n"
     "nya> \"cat\".pad_right(6, \".\")\n"
     "\"cat...\""},

    {"str.center", "str.center(width, fill=\" \")",
     "Adds fill characters on both sides so the text sits in the middle of\n"
     "width characters.\n"
     "\n"
     "nya> \"cat\".center(7, \"*\")\n"
     "\"**cat**\""},

    {"str.repeat", "str.repeat(n)",
     "Returns the text written n times in a row.\n"
     "\n"
     "A negative n is a ValueError: repeat() needs a number that isn't\n"
     "negative, got -1.\n"
     "\n"
     "nya> \"meow \".repeat(3)\n"
     "\"meow meow meow \""},

    {"str.reverse", "str.reverse()",
     "Returns the text written backwards.\n"
     "\n"
     "nya> \"stressed\".reverse()\n"
     "\"desserts\""},

    {"str.format", "str.format(values)",
     "Fills the {name} holes in the text with values from a dict.\n"
     "\n"
     "Ordinary \"strings\" fill their own holes already, so this is for text\n"
     "kept in a raw string r\"...\" or read from somewhere else. {{ and }}\n"
     "give a real brace. A name that is not in the dict is a KeyError.\n"
     "\n"
     "nya> r\"{pet} has {n} lives\".format({\"pet\": \"Mochi\", \"n\": 9})\n"
     "\"Mochi has 9 lives\""},

    /* ---- list ---- */
    {"list.append", "list.append(item)",
     "Adds item to the end of the list, changing the list itself.\n"
     "\n"
     "It gives back nothing (void).\n"
     "\n"
     "nya> cat xs = [1, 2]\n"
     "nya> xs.append(3)\n"
     "nya> xs\n"
     "[1, 2, 3]"},

    {"list.extend", "list.extend(items)",
     "Adds every item of another list (or tuple, set, range) to the end.\n"
     "\n"
     "The list itself changes and nothing is given back. append adds one\n"
     "thing; extend adds many.\n"
     "\n"
     "nya> cat xs = [1]\n"
     "nya> xs.extend([2, 3])\n"
     "nya> xs\n"
     "[1, 2, 3]"},

    {"list.insert", "list.insert(index, item)",
     "Puts item into the list at position index, pushing the rest along.\n"
     "\n"
     "Positions count from 0 and a negative index counts from the end. An\n"
     "index that is too big or too small just puts the item at the end or\n"
     "the start. The list changes and nothing is given back.\n"
     "\n"
     "nya> cat xs = [\"a\", \"c\"]\n"
     "nya> xs.insert(1, \"b\")\n"
     "nya> xs\n"
     "[\"a\", \"b\", \"c\"]"},

    {"list.pop", "list.pop(index=-1)",
     "Takes an item out of the list and gives it back (the last one by\n"
     "default).\n"
     "\n"
     "A negative index counts from the end. An empty list is an IndexError:\n"
     "Can't pop from an empty list. A position that does not exist is an\n"
     "IndexError such as: Index 5 is out of range for a list of length 3.\n"
     "\n"
     "nya> cat xs = [10, 20, 30]\n"
     "nya> xs.pop()\n"
     "30\n"
     "nya> xs.pop(0)\n"
     "10\n"
     "nya> xs\n"
     "[20]"},

    {"list.remove", "list.remove(item)",
     "Removes the first item equal to the given one, changing the list.\n"
     "\n"
     "If the item is not there it is a ValueError, for example: 9 isn't in\n"
     "the list.\n"
     "\n"
     "nya> cat xs = [\"a\", \"b\", \"a\"]\n"
     "nya> xs.remove(\"a\")\n"
     "nya> xs\n"
     "[\"b\", \"a\"]"},

    {"list.index", "list.index(item)",
     "Returns the position of the first item equal to the given one.\n"
     "\n"
     "Positions count from 0. If the item is not there it is a ValueError,\n"
     "for example: 9 isn't in the list.\n"
     "\n"
     "nya> [\"a\", \"b\", \"c\"].index(\"c\")\n"
     "2"},

    {"list.count", "list.count(item)",
     "Counts how many items are equal to the given one.\n"
     "\n"
     "nya> [1, 2, 1, 1].count(1)\n"
     "3"},

    {"list.sort", "list.sort(key=void, reverse=asleep)",
     "Puts the list in order, changing the list itself.\n"
     "\n"
     "Smallest comes first. key is a function that picks what to compare\n"
     "(for example len); reverse=awake puts the biggest first. Items that\n"
     "cannot be compared, like a number and a str, are a TypeError. It\n"
     "gives back nothing; use sorted to get a new list instead.\n"
     "\n"
     "nya> cat xs = [3, 1, 2]\n"
     "nya> xs.sort()\n"
     "nya> xs\n"
     "[1, 2, 3]\n"
     "nya> xs.sort(reverse=awake)\n"
     "nya> xs\n"
     "[3, 2, 1]"},

    {"list.sorted", "list.sorted(key=void, reverse=asleep)",
     "Returns a new list with the items in order, leaving this list alone.\n"
     "\n"
     "It takes the same key and reverse as sort.\n"
     "\n"
     "nya> cat xs = [\"ccc\", \"a\", \"bb\"]\n"
     "nya> xs.sorted(key=len)\n"
     "[\"a\", \"bb\", \"ccc\"]\n"
     "nya> xs\n"
     "[\"ccc\", \"a\", \"bb\"]"},

    {"list.reverse", "list.reverse()",
     "Turns the list around so the last item is first, changing the list.\n"
     "\n"
     "It gives back nothing.\n"
     "\n"
     "nya> cat xs = [1, 2, 3]\n"
     "nya> xs.reverse()\n"
     "nya> xs\n"
     "[3, 2, 1]"},

    {"list.copy", "list.copy()",
     "Returns a new list with the same items.\n"
     "\n"
     "Changing the copy does not change the original.\n"
     "\n"
     "nya> cat xs = [1, 2]\n"
     "nya> cat ys = xs.copy()\n"
     "nya> ys.append(3)\n"
     "nya> xs\n"
     "[1, 2]"},

    {"list.clear", "list.clear()",
     "Removes every item, leaving an empty list.\n"
     "\n"
     "nya> cat xs = [1, 2, 3]\n"
     "nya> xs.clear()\n"
     "nya> xs\n"
     "[]"},

    {"list.map", "list.map(fn)",
     "Returns a new list made by calling fn on every item.\n"
     "\n"
     "fn takes one item and gives back the new one. This list is not\n"
     "changed.\n"
     "\n"
     "nya> [1, 2, 3].map(kitten(x): x * 10)\n"
     "[10, 20, 30]"},

    {"list.filter", "list.filter(fn)",
     "Returns a new list with only the items for which fn gives something\n"
     "true.\n"
     "\n"
     "nya> [1, 2, 3, 4].filter(kitten(x): x % 2 == 0)\n"
     "[2, 4]"},

    {"list.find", "list.find(fn)",
     "Returns the first item for which fn gives something true, or void if\n"
     "there is none.\n"
     "\n"
     "nya> [1, 5, 8, 9].find(kitten(x): x > 4)\n"
     "5"},

    {"list.reduce", "list.reduce(fn, initial)",
     "Squashes the list into one value by calling fn(total, item) for each\n"
     "item in turn.\n"
     "\n"
     "With an initial value the total starts there. Without it the total\n"
     "starts as the first item. An empty list with no initial is a\n"
     "ValueError: reduce() of an empty list needs an initial value.\n"
     "\n"
     "nya> [1, 2, 3, 4].reduce(kitten(total, x): total + x)\n"
     "10\n"
     "nya> [1, 2, 3].reduce(kitten(total, x): total + x, 100)\n"
     "106"},

    {"list.join", "list.join(sep)",
     "Glues the items into one text, with sep between them.\n"
     "\n"
     "Items that are not text are turned into text first.\n"
     "\n"
     "nya> [\"a\", \"b\", \"c\"].join(\"-\")\n"
     "\"a-b-c\"\n"
     "nya> [1, 2, 3].join(\", \")\n"
     "\"1, 2, 3\""},

    /* ---- tuple ---- */
    {"tuple.count", "tuple.count(item)",
     "Counts how many items in the tuple are equal to the given one.\n"
     "\n"
     "nya> (1, 2, 1).count(1)\n"
     "2"},

    {"tuple.index", "tuple.index(item)",
     "Returns the position of the first item equal to the given one.\n"
     "\n"
     "Positions count from 0. If the item is not there it is a ValueError,\n"
     "for example: 9 isn't in the tuple.\n"
     "\n"
     "nya> (\"a\", \"b\", \"c\").index(\"b\")\n"
     "1"},

    /* ---- dict ---- */
    {"dict.keys", "dict.keys()",
     "Returns a list of all the keys, in the order they were added.\n"
     "\n"
     "It is a snapshot, so changing the dict while looping over it is fine.\n"
     "\n"
     "nya> {\"a\": 1, \"b\": 2}.keys()\n"
     "[\"a\", \"b\"]"},

    {"dict.values", "dict.values()",
     "Returns a list of all the values, in the order they were added.\n"
     "\n"
     "nya> {\"a\": 1, \"b\": 2}.values()\n"
     "[1, 2]"},

    {"dict.items", "dict.items()",
     "Returns a list of (key, value) pairs.\n"
     "\n"
     "Handy in a loop: for k, v in d.items() gives each key with its value.\n"
     "\n"
     "nya> {\"a\": 1, \"b\": 2}.items()\n"
     "[(\"a\", 1), (\"b\", 2)]"},

    {"dict.get", "dict.get(key, default=void)",
     "Returns the value for key, or default if the key is not there.\n"
     "\n"
     "Unlike d[key] it never raises a KeyError. With no default you get\n"
     "void.\n"
     "\n"
     "nya> cat d = {\"cats\": 3}\n"
     "nya> d.get(\"cats\")\n"
     "3\n"
     "nya> d.get(\"dogs\", 0)\n"
     "0"},

    {"dict.pop", "dict.pop(key, default)",
     "Removes key from the dict and gives back its value.\n"
     "\n"
     "If the key is missing it gives back default when you passed one.\n"
     "Otherwise it is a KeyError, for example: Key \"z\" isn't in the dict.\n"
     "\n"
     "nya> cat d = {\"a\": 1, \"b\": 2}\n"
     "nya> d.pop(\"a\")\n"
     "1\n"
     "nya> d\n"
     "{\"b\": 2}\n"
     "nya> d.pop(\"z\", 0)\n"
     "0"},

    {"dict.update", "dict.update(other)",
     "Copies every key and value of another dict into this one.\n"
     "\n"
     "Keys that already exist get the new value. It changes this dict and\n"
     "gives back nothing.\n"
     "\n"
     "nya> cat d = {\"a\": 1}\n"
     "nya> d.update({\"a\": 10, \"b\": 2})\n"
     "nya> d\n"
     "{\"a\": 10, \"b\": 2}"},

    {"dict.copy", "dict.copy()",
     "Returns a new dict with the same keys and values.\n"
     "\n"
     "Changing the copy does not change the original.\n"
     "\n"
     "nya> cat d = {\"a\": 1}\n"
     "nya> cat e = d.copy()\n"
     "nya> e[\"b\"] = 2\n"
     "nya> d\n"
     "{\"a\": 1}"},

    {"dict.clear", "dict.clear()",
     "Removes every key and value, leaving an empty dict.\n"
     "\n"
     "nya> cat d = {\"a\": 1}\n"
     "nya> d.clear()\n"
     "nya> d\n"
     "{}"},

    {"dict.setdefault", "dict.setdefault(key, default=void)",
     "Gives back the value for key; if the key is missing it first adds it\n"
     "with default.\n"
     "\n"
     "nya> cat d = {\"a\": 1}\n"
     "nya> d.setdefault(\"b\", 5)\n"
     "5\n"
     "nya> d.setdefault(\"a\", 99)\n"
     "1\n"
     "nya> d\n"
     "{\"a\": 1, \"b\": 5}"},

    /* ---- set ---- */
    {"set.add", "set.add(item)",
     "Puts item into the set (nothing happens if it is already there).\n"
     "\n"
     "The set changes and nothing is given back.\n"
     "\n"
     "nya> cat s = {1, 2}\n"
     "nya> s.add(2)\n"
     "nya> s.add(3)\n"
     "nya> s\n"
     "{1, 2, 3}"},

    {"set.remove", "set.remove(item)",
     "Takes item out of the set.\n"
     "\n"
     "If it is not in the set it is a KeyError, for example: 9 isn't in\n"
     "the set. Use discard if a missing item is fine.\n"
     "\n"
     "nya> cat s = {1, 2, 3}\n"
     "nya> s.remove(2)\n"
     "nya> s\n"
     "{1, 3}"},

    {"set.discard", "set.discard(item)",
     "Takes item out of the set if it is there, and does nothing if not.\n"
     "\n"
     "nya> cat s = {1, 2}\n"
     "nya> s.discard(9)\n"
     "nya> s.discard(1)\n"
     "nya> s\n"
     "{2}"},

    {"set.union", "set.union(*others)",
     "Returns a new set with the items of this set and all the others.\n"
     "\n"
     "The others can be sets, lists or any other collection. The same\n"
     "thing can be written a | b.\n"
     "\n"
     "nya> {1, 2}.union({2, 3}, [4])\n"
     "{1, 2, 3, 4}"},

    {"set.intersection", "set.intersection(*others)",
     "Returns a new set with only the items that are in this set and in\n"
     "all the others.\n"
     "\n"
     "The same thing can be written a & b.\n"
     "\n"
     "nya> {1, 2, 3}.intersection({2, 3, 4})\n"
     "{2, 3}"},

    {"set.difference", "set.difference(*others)",
     "Returns a new set with the items of this set that are in none of the\n"
     "others.\n"
     "\n"
     "The same thing can be written a - b.\n"
     "\n"
     "nya> {1, 2, 3}.difference({2})\n"
     "{1, 3}"},

    {"set.copy", "set.copy()",
     "Returns a new set with the same items.\n"
     "\n"
     "nya> cat s = {1, 2}\n"
     "nya> cat t = s.copy()\n"
     "nya> t.add(3)\n"
     "nya> s\n"
     "{1, 2}"},

    {"set.clear", "set.clear()",
     "Removes every item, leaving an empty set.\n"
     "\n"
     "nya> cat s = {1, 2}\n"
     "nya> s.clear()\n"
     "nya> len(s)\n"
     "0"},

    /* ---- file (the type of open(...)) and generator: listed under `methods` too ---- */
    {"file.read", "file.read()",
     "Reads everything that is left in the file and returns it as one text.\n"
     "\n"
     "The file must be open for reading (mode \"r\"). Windows line endings\n"
     "are turned into plain new lines. A closed file is a ValueError: The\n"
     "file is closed.\n"
     "\n"
     "    with open(\"notes.txt\") as f:\n"
     "        cat text = f.read()"},

    {"file.read_line", "file.read_line()",
     "Reads the next line of the file, without its new line, or gives void\n"
     "at the end of the file.\n"
     "\n"
     "    with open(\"notes.txt\") as f:\n"
     "        cat first = f.read_line()"},

    {"file.lines", "file.lines()",
     "Reads everything that is left in the file as a list of lines.\n"
     "\n"
     "The new line characters are removed.\n"
     "\n"
     "    with open(\"notes.txt\") as f:\n"
     "        for line in f.lines():\n"
     "            purr(line)"},

    {"file.write", "file.write(text)",
     "Writes text into the file and gives back nothing.\n"
     "\n"
     "The file must be open with mode \"w\" or \"a\", otherwise it is a\n"
     "ValueError: The file isn't open for writing. Only a str can be\n"
     "written. Add \"\\n\" yourself where you want a new line.\n"
     "\n"
     "    with open(\"notes.txt\", \"w\") as f:\n"
     "        f.write(\"meow\\n\")"},

    {"file.close", "file.close()",
     "Closes the file so it can be used by other programs.\n"
     "\n"
     "Closing a file twice is fine. A with block closes the file for you,\n"
     "so you rarely need this.\n"
     "\n"
     "    cat f = open(\"notes.txt\", \"w\")\n"
     "    f.write(\"meow\")\n"
     "    f.close()"},

    {"file.enter", "file.enter()",
     "Called by with when its block starts; it gives back the file itself.\n"
     "\n"
     "You never call this yourself: with open(...) as f does it."},

    {"file.leave", "file.leave(error)",
     "Called by with when its block ends; it closes the file.\n"
     "\n"
     "You never call this yourself: with open(...) as f does it."},

    {"generator.close", "generator.close()",
     "Stops the generator early so it will not give out any more values.\n"
     "\n"
     "A generator that has not started just stops. One that is paused at a\n"
     "drop is ended there.\n"
     "\n"
     "nya> think count_up():\n"
     "...     drop 1\n"
     "...     drop 2\n"
     "...\n"
     "nya> cat g = count_up()\n"
     "nya> next(g)\n"
     "1\n"
     "nya> g.close()\n"
     "nya> list(g)\n"
     "[]"},

    {NULL, NULL, NULL}};
