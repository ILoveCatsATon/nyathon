/* help text: builtin functions, built-in types, error clans. Written for a beginner: the
 * first sentence says what it does and stands alone (it is shown in lists); examples are `nya> `
 * lines with real output and are checked by `nyathon --help-examples`. */
#include "help.h"

const HelpEntry help_core[] = {
    {"topic:help", NULL,
     "Welcome to Nyathon's help!\n"
     "\n"
     "help(x) explains x: a function, a type, a module, or a value.\n"
     "help(\"for\") explains a keyword. Some ideas to try:\n"
     "\n"
     "  help(len)          help(str)          help(\"think\")\n"
     "  help(\"keywords\")   help(\"modules\")    help(math) after adopt math\n"
     "\n"
     "Write your own help notes: put a \"\"\"string\"\"\" as the first line of\n"
     "a think or a clan, and help() will show it."},

    {"help", "help(x)",
     "Shows help for x: a function, a type, a module, a value, or a word in\n"
     "quotes such as \"for\". With no argument it shows a short welcome.\n"
     "\n"
     "nya> help(\"zzz\")\n"
     "No help for 'zzz'. Try help(\"keywords\")."},

    {"len", "len(value)",
     "Counts the items in a list, tuple, dict, set or range, or the\n"
     "characters in a str.\n"
     "\n"
     "nya> len([4, 5, 6])\n"
     "3\n"
     "nya> len(\"meow\")\n"
     "4\n"
     "\n"
     "Something with no length is a TypeError: len() needs a str, list,\n"
     "tuple, dict, set or range, got int."},

    {"int", NULL,
     "Whole numbers, and the function that makes them.\n"
     "\n"
     "int(x) turns x into a whole number: a str such as \"42\", a float (the\n"
     "part after the point is dropped), or awake/asleep (1 or 0).\n"
     "\n"
     "nya> int(\"42\") + 1\n"
     "43\n"
     "nya> int(3.9)\n"
     "3\n"
     "nya> int(-3.9)\n"
     "-3\n"
     "\n"
     "A str that is not a number is a ValueError."},

    {"purr", "purr(*values, sep=\" \", end=\"\\n\")",
     "Prints the values on the screen, then starts a new line.\n"
     "\n"
     "Give it any number of values. They are printed with a space between\n"
     "them. sep is what goes between the values, and end is what goes after\n"
     "the last one (end=\"\" keeps the next print on the same line).\n"
     "\n"
     "nya> purr(\"cats:\", 3, awake)\n"
     "cats: 3 awake\n"
     "nya> purr(\"a\", \"b\", \"c\", sep=\"-\")\n"
     "a-b-c\n"
     "\n"
     "Calling purr() with no values prints an empty line. sep and end must\n"
     "be a str: purr(sep=1) is a TypeError: purr() argument 'sep' must be a\n"
     "str, got int."},

    {"meow", "meow(prompt)",
     "Waits for you to type a line and press Enter, then gives it back as a\n"
     "str.\n"
     "\n"
     "prompt is optional text shown first, so you know what to type. The\n"
     "Enter key is not part of the answer. At the end of the input (nothing\n"
     "more to read) it gives back void.\n"
     "\n"
     "    cat name = meow(\"What is your name? \")\n"
     "    purr(\"Hello, {name}!\")\n"
     "\n"
     "The answer is always a str, even if you type digits. Use int(...) to\n"
     "turn it into a number: int(meow(\"How old? \"))."},

    {"type", "type(value)",
     "Tells you what kind of thing a value is.\n"
     "\n"
     "type(value) gives back the type of the value, which you can compare\n"
     "with == or print.\n"
     "\n"
     "nya> type(5)\n"
     "<type int>\n"
     "nya> type(\"hi\")\n"
     "<type str>\n"
     "nya> type(5) == int\n"
     "awake\n"
     "nya> type([1, 2])\n"
     "<type list>\n"
     "nya> type(type(5))\n"
     "<type type>\n"
     "\n"
     "For a value made from a clan it gives that clan, and for a breed value\n"
     "it gives the breed. The type of a type is type, shown as <type type>.\n"
     "Use isinstance(value, kind) to ask a yes or no question instead.\n"
     "type itself is a function, so type(type) is <type function>."},

    {"isinstance", "isinstance(value, type)",
     "Says awake if the value is of the given type, and asleep if not.\n"
     "\n"
     "type is a type such as int, str or list, a clan, or a breed. You can\n"
     "give several types in a tuple, and the answer is awake if the value\n"
     "matches any of them.\n"
     "\n"
     "nya> isinstance(5, int)\n"
     "awake\n"
     "nya> isinstance(\"5\", int)\n"
     "asleep\n"
     "nya> isinstance(5, (str, int))\n"
     "awake\n"
     "\n"
     "Careful: awake and asleep are bools, and a bool is not an int, so\n"
     "isinstance(awake, int) is asleep. If the second argument is not a type\n"
     "you get a TypeError: isinstance() needs a type (or a tuple of types)\n"
     "as its second argument."},

    {"abs", "abs(x)",
     "Gives the size of a number without its minus sign.\n"
     "\n"
     "nya> abs(-7)\n"
     "7\n"
     "nya> abs(2.5)\n"
     "2.5\n"
     "nya> abs(-0.5)\n"
     "0.5\n"
     "\n"
     "Something that is not a number is a TypeError: abs() needs a number,\n"
     "got str."},

    {"round", "round(x, digits)",
     "Rounds a number to the nearest whole number, or to digits decimals.\n"
     "\n"
     "With one argument you get a whole number (an int). digits is how many\n"
     "numbers to keep after the point; a negative digits rounds to tens,\n"
     "hundreds and so on. When a number is exactly halfway, it goes to the\n"
     "even neighbour, so round(2.5) is 2 and round(3.5) is 4.\n"
     "\n"
     "nya> round(3.7)\n"
     "4\n"
     "nya> round(3.14159, 2)\n"
     "3.14\n"
     "nya> round(1234, -2)\n"
     "1200\n"
     "nya> round(2.5)\n"
     "2\n"
     "\n"
     "A str is a TypeError: round() needs a number, got str."},

    {"hex", "hex(x)",
     "Writes a whole number in base 16 (hexadecimal) as a str starting with\n"
     "0x.\n"
     "\n"
     "nya> hex(255)\n"
     "\"0xff\"\n"
     "nya> hex(-16)\n"
     "\"-0x10\"\n"
     "\n"
     "Hexadecimal uses the digits 0-9 and a-f, and is common for colours and\n"
     "memory. You can read it back with int(\"ff\", 16). A float is a\n"
     "TypeError: hex() needs a whole number, got float."},

    {"bin", "bin(x)",
     "Writes a whole number in base 2 (binary) as a str starting with 0b.\n"
     "\n"
     "nya> bin(5)\n"
     "\"0b101\"\n"
     "nya> bin(0)\n"
     "\"0b0\"\n"
     "\n"
     "Binary uses only 0 and 1, the way a computer stores numbers. You can\n"
     "read it back with int(\"101\", 2). A float is a TypeError: bin() needs a\n"
     "whole number, got float."},

    {"chr", "chr(code)",
     "Gives the one-character str for a character code number.\n"
     "\n"
     "It is the opposite of ord().\n"
     "\n"
     "nya> chr(97)\n"
     "\"a\"\n"
     "nya> chr(65)\n"
     "\"A\"\n"
     "\n"
     "A number that is not a valid character code is a ValueError: chr()\n"
     "needs a number from 0 to 1114111 that isn't a surrogate."},

    {"ord", "ord(text)",
     "Gives the character code number of a str with exactly one character.\n"
     "\n"
     "It is the opposite of chr(). Every letter, digit and symbol has its\n"
     "own code number.\n"
     "\n"
     "nya> ord(\"a\")\n"
     "97\n"
     "nya> ord(\"A\")\n"
     "65\n"
     "\n"
     "A str with zero or several characters is a TypeError: ord() needs a\n"
     "str with exactly one character, got 2 characters."},

    {"enumerate", "enumerate(items, start=0)",
     "Pairs each item with its position, so you can count while you loop.\n"
     "\n"
     "You get a list of (position, item) tuples. start is the number the\n"
     "counting begins at.\n"
     "\n"
     "If the items come from a file, a generator or an iterator, you get an\n"
     "iterator instead of a list, which works lazily. Loop over it with\n"
     "for, or use list(...) to see everything.\n"
     "\n"
     "nya> enumerate([\"a\", \"b\", \"c\"])\n"
     "[(0, \"a\"), (1, \"b\"), (2, \"c\")]\n"
     "nya> enumerate([\"a\", \"b\"], 1)\n"
     "[(1, \"a\"), (2, \"b\")]\n"
     "\n"
     "It is most useful in a for loop:\n"
     "\n"
     "    for place, name in enumerate([\"Tom\", \"Kit\"], 1):\n"
     "        purr(place, name)"},

    {"zip", "zip(*items)",
     "Joins lists side by side: the first items together, then the second\n"
     "ones, and so on.\n"
     "\n"
     "You get a list of tuples. It stops when the shortest list runs out.\n"
     "\n"
     "If any of the items come from a file, a generator or an iterator, you\n"
     "get an iterator instead of a list, which works lazily. Loop over it\n"
     "with for, or use list(...) to see everything.\n"
     "\n"
     "nya> zip([1, 2, 3], [\"a\", \"b\", \"c\"])\n"
     "[(1, \"a\"), (2, \"b\"), (3, \"c\")]\n"
     "nya> zip([1, 2, 3], [\"a\", \"b\"])\n"
     "[(1, \"a\"), (2, \"b\")]\n"
     "nya> dict(zip([\"x\", \"y\"], [10, 20]))\n"
     "{\"x\": 10, \"y\": 20}\n"
     "\n"
     "It does not take keyword arguments: that is a TypeError."},

    {"map", "map(fn, items)",
     "Calls the function fn on every item and gives back the results.\n"
     "\n"
     "fn is a function that takes one item. You get a new list; the old one\n"
     "is not changed.\n"
     "\n"
     "If the items come from a file, a generator or an iterator, you get an\n"
     "iterator instead of a list, which works lazily. Loop over it with\n"
     "for, or use list(...) to see everything.\n"
     "\n"
     "nya> map(kitten(x): x * 2, [1, 2, 3])\n"
     "[2, 4, 6]\n"
     "nya> map(len, [\"a\", \"bb\", \"ccc\"])\n"
     "[1, 2, 3]\n"
     "\n"
     "If fn is not a function you get a TypeError: map() argument 'fn' must\n"
     "be a function, got int."},

    {"filter", "filter(fn, items)",
     "Keeps only the items for which the function fn says awake.\n"
     "\n"
     "fn takes one item. If fn is void, the items that count as awake\n"
     "themselves are kept (so 0, \"\" and empty things are dropped).\n"
     "\n"
     "If the items come from a file, a generator or an iterator, you get an\n"
     "iterator instead of a list, which works lazily. Loop over it with\n"
     "for, or use list(...) to see everything.\n"
     "\n"
     "nya> filter(kitten(x): x % 2 == 1, range(6))\n"
     "[1, 3, 5]\n"
     "nya> filter(void, [0, 1, \"\", \"a\"])\n"
     "[1, \"a\"]"},

    {"reduce", "reduce(fn, items, initial)",
     "Combines all the items into one value by calling fn on a running total\n"
     "and the next item.\n"
     "\n"
     "fn takes two values: the total so far and the next item. initial is\n"
     "where the total starts; leave it out to start with the first item.\n"
     "\n"
     "nya> reduce(kitten(a, b): a + b, [1, 2, 3, 4])\n"
     "10\n"
     "nya> reduce(kitten(a, b): a * b, [1, 2, 3], 10)\n"
     "60\n"
     "\n"
     "With no items and no initial value there is nothing to give back, so\n"
     "you get a ValueError: reduce() of an empty sequence needs an initial\n"
     "value."},

    {"sum", "sum(items, start=0)",
     "Adds up all the items.\n"
     "\n"
     "start is the number to begin with. Items can also be added with + if\n"
     "they are not numbers, for example lists.\n"
     "\n"
     "nya> sum([1, 2, 3])\n"
     "6\n"
     "nya> sum([0.5, 0.25])\n"
     "0.75\n"
     "nya> sum([1, 2], 10)\n"
     "13\n"
     "nya> sum([[1], [2]], [])\n"
     "[1, 2]\n"
     "\n"
     "Mixing things that can't be added is a TypeError, such as sum([\"a\"]):\n"
     "Can't use '+' with int and str."},

    {"min", "min(*items, key=void)",
     "Gives the smallest item. Give it a list, or several values.\n"
     "\n"
     "With key (a function), items are compared by key(item) instead of by\n"
     "themselves, but you still get the item.\n"
     "\n"
     "nya> min(3, 1, 2)\n"
     "1\n"
     "nya> min([4, 9, 2])\n"
     "2\n"
     "nya> min([\"bb\", \"a\", \"ccc\"], key=len)\n"
     "\"a\"\n"
     "\n"
     "Nothing to compare is an error: min([]) is a ValueError: min() of an\n"
     "empty sequence."},

    {"max", "max(*items, key=void)",
     "Gives the biggest item. Give it a list, or several values.\n"
     "\n"
     "With key (a function), items are compared by key(item) instead of by\n"
     "themselves, but you still get the item.\n"
     "\n"
     "nya> max(3, 1, 2)\n"
     "3\n"
     "nya> max([4, 9, 2])\n"
     "9\n"
     "nya> max([\"bb\", \"a\", \"ccc\"], key=len)\n"
     "\"ccc\"\n"
     "\n"
     "Nothing to compare is an error: max([]) is a ValueError: max() of an\n"
     "empty sequence."},

    {"sorted", "sorted(items, key=void, reverse=asleep)",
     "Gives a new list with the items in order, smallest first.\n"
     "\n"
     "The original is not changed. key is a function that says what to sort\n"
     "by, and reverse=awake puts the biggest first.\n"
     "\n"
     "nya> sorted([3, 1, 2])\n"
     "[1, 2, 3]\n"
     "nya> sorted([\"b\", \"a\", \"c\"], reverse=awake)\n"
     "[\"c\", \"b\", \"a\"]\n"
     "nya> sorted([\"bb\", \"a\", \"ccc\"], key=len)\n"
     "[\"a\", \"bb\", \"ccc\"]\n"
     "nya> sorted(\"cab\")\n"
     "[\"a\", \"b\", \"c\"]"},

    {"reversed", "reversed(items)",
     "Gives a new list with the items in the opposite order.\n"
     "\n"
     "nya> reversed([1, 2, 3])\n"
     "[3, 2, 1]\n"
     "nya> reversed(\"abc\")\n"
     "[\"c\", \"b\", \"a\"]\n"
     "nya> reversed(range(3))\n"
     "[2, 1, 0]"},

    {"any", "any(items)",
     "Says awake if at least one item counts as awake.\n"
     "\n"
     "An empty list gives asleep, because there is nothing that is awake.\n"
     "\n"
     "nya> any([0, 0, 1])\n"
     "awake\n"
     "nya> any([0, \"\", []])\n"
     "asleep\n"
     "nya> any([])\n"
     "asleep"},

    {"all", "all(items)",
     "Says awake if every item counts as awake.\n"
     "\n"
     "An empty list gives awake, because nothing is asleep.\n"
     "\n"
     "nya> all([1, 2, 3])\n"
     "awake\n"
     "nya> all([1, 0, 3])\n"
     "asleep\n"
     "nya> all([])\n"
     "awake"},

    {"iter", "iter(items)",
     "Makes an iterator: something that hands out the items one at a time.\n"
     "\n"
     "Use next() to get each item. A for loop does this for you; iter()\n"
     "is for when you want to step through by hand.\n"
     "\n"
     "nya> cat it = iter([\"a\", \"b\"])\n"
     "nya> next(it)\n"
     "\"a\"\n"
     "nya> next(it)\n"
     "\"b\""},

    {"next", "next(iterator, default)",
     "Gives the next item from an iterator made by iter(), or from a\n"
     "generator or an open file (its next line).\n"
     "\n"
     "default is what to give back when there are no items left. Without\n"
     "it, running out is a StopIteration error: The iterator has no more\n"
     "items.\n"
     "\n"
     "nya> cat it = iter([10, 20])\n"
     "nya> next(it)\n"
     "10\n"
     "nya> next(it)\n"
     "20\n"
     "nya> next(it, \"done\")\n"
     "\"done\""},

    {"hasattr", "hasattr(value, name)",
     "Says awake if the value has a part with that name.\n"
     "\n"
     "name is a str. A part can be a method, such as \"upper\" on a str, or a\n"
     "field of a clan.\n"
     "\n"
     "nya> hasattr(\"hi\", \"upper\")\n"
     "awake\n"
     "nya> hasattr(5, \"nope\")\n"
     "asleep"},

    {"getattr", "getattr(value, name, default)",
     "Gives the part of a value that has the given name, looked up from a str.\n"
     "\n"
     "default is given back when there is no such part. Without it, a\n"
     "missing name is an AttributeError.\n"
     "\n"
     "nya> getattr(\"hi\", \"nope\", \"none\")\n"
     "\"none\"\n"
     "nya> getattr([1, 2, 2], \"count\")(2)\n"
     "2\n"
     "\n"
     "Here getattr(...) gave back the method list.count, and (2) called it."},

    {"setattr", "setattr(value, name, item)",
     "Sets the part of a value with the given name, looked up from a str.\n"
     "\n"
     "It works on clan instances. name is a str, item is the new value.\n"
     "\n"
     "nya> clan Cat:\n"
     "...     cat name = \"Tom\"\n"
     "...\n"
     "nya> cat c = Cat()\n"
     "nya> setattr(c, \"name\", \"Kit\")\n"
     "nya> c.name\n"
     "\"Kit\"\n"
     "\n"
     "Values such as numbers, strs and lists have no parts you can set, so\n"
     "setattr(5, \"x\", 1) is a TypeError: Can't set an attribute on a value\n"
     "of type int."},

    {"dir", "dir(value)",
     "Lists the names of the things a value can do or hold, in order.\n"
     "\n"
     "It gives a list of strs: the methods of a str or a list, the fields\n"
     "and methods of a clan instance, or the contents of a module.\n"
     "\n"
     "nya> clan Cat:\n"
     "...     cat name = \"Tom\"\n"
     "...     think speak():\n"
     "...         bring_back \"meow\"\n"
     "...\n"
     "nya> dir(Cat())\n"
     "[\"name\", \"speak\"]\n"
     "nya> dir(5)\n"
     "[]"},

    {"id", "id(value)",
     "Gives a number that identifies the value itself.\n"
     "\n"
     "Two names for the same list have the same id, and two separate lists\n"
     "with equal contents do not. Whole numbers just give themselves.\n"
     "\n"
     "nya> cat a = [1]\n"
     "nya> cat b = a\n"
     "nya> id(a) == id(b)\n"
     "awake\n"
     "nya> id(a) == id([1])\n"
     "asleep"},

    {"hash", "hash(value)",
     "Gives a number worked out from the value, the same every time for equal\n"
     "values.\n"
     "\n"
     "Dicts and sets use it to find things fast. Equal values give the same\n"
     "hash. Lists, dicts and sets can change, so they have no hash:\n"
     "hash([1]) is a TypeError: unhashable type: 'list'.\n"
     "\n"
     "nya> hash(7) == hash(7)\n"
     "awake\n"
     "nya> hash(\"cat\") == hash(\"cat\")\n"
     "awake\n"
     "nya> hash(\"cat\") == hash(\"dog\")\n"
     "asleep"},

    {"repr", "repr(value)",
     "Gives a str that shows the value the way you would write it in code.\n"
     "\n"
     "purr shows a value for people to read; repr shows it so you can see\n"
     "exactly what it is, such as the quotes around a str.\n"
     "\n"
     "nya> purr(\"hi\")\n"
     "hi\n"
     "nya> purr(repr(\"hi\"))\n"
     "\"hi\"\n"
     "nya> purr(repr([1, \"a\", awake]))\n"
     "[1, \"a\", awake]"},

    {"open", "open(path, mode=\"r\")",
     "Opens a file and gives back a file you can read or write.\n"
     "\n"
     "path is the file name. mode is \"r\" to read (the default), \"w\" to write\n"
     "a new file (an old one with that name is emptied) or \"a\" to add to the\n"
     "end. Close it with close(), or use with so it closes itself.\n"
     "\n"
     "    with open(\"notes.txt\", \"w\") as f:\n"
     "        f.write(\"meow\")\n"
     "    with open(\"notes.txt\") as f:\n"
     "        purr(f.read())\n"
     "\n"
     "A file that can't be opened is a FileError: Can't open 'x.txt' (No\n"
     "such file or directory). A mode other than r, w or a is a ValueError:\n"
     "Unknown file mode \"q\". Use \"r\", \"w\" or \"a\"."},

    {"float", NULL,
     "Numbers with a decimal point, and the function that makes them.\n"
     "\n"
     "float(x) turns x into a float: a whole number, a str such as \"2.5\", or\n"
     "awake/asleep (1.0 or 0.0). With no argument it gives 0.0.\n"
     "\n"
     "nya> float(\"2.5\") + 1\n"
     "3.5\n"
     "nya> float(3)\n"
     "3.0\n"
     "nya> float(\"1e3\")\n"
     "1000.0\n"
     "\n"
     "A str that is not a number is a ValueError: Can't turn \"abc\" into a\n"
     "float."},

    {"str", NULL,
     "Text, and the function that makes it.\n"
     "\n"
     "str(x) turns any value into text, the same way purr would show it.\n"
     "With no argument it gives an empty str. A str is written in quotes and\n"
     "is made of characters; \"{x}\" puts a value into text.\n"
     "\n"
     "nya> str(42) + \"!\"\n"
     "\"42!\"\n"
     "nya> str(awake)\n"
     "\"awake\"\n"
     "nya> str([1, 2])\n"
     "\"[1, 2]\"\n"
     "nya> len(str(2.5))\n"
     "3"},

    {"bool", NULL,
     "The yes-or-no type: only awake (yes) or asleep (no), and the function\n"
     "that makes them.\n"
     "\n"
     "bool(x) says whether x counts as awake. Zero, 0.0, \"\" (empty text),\n"
     "empty lists, tuples, dicts, sets, void, and asleep count as asleep.\n"
     "Everything else counts as awake.\n"
     "\n"
     "nya> bool(0)\n"
     "asleep\n"
     "nya> bool(\"\")\n"
     "asleep\n"
     "nya> bool([1])\n"
     "awake\n"
     "nya> bool(\"asleep\")\n"
     "awake\n"
     "\n"
     "A bool is not a number: awake + 1 is a TypeError."},

    {"void", NULL,
     "The type of void, which means \"nothing here\".\n"
     "\n"
     "void is what a think gives back when it has no bring_back, and what\n"
     "meow gives at the end of the input. It counts as asleep when tested.\n"
     "\n"
     "nya> type(void)\n"
     "<type void>\n"
     "nya> bool(void)\n"
     "asleep\n"
     "nya> str(void)\n"
     "\"void\""},

    {"list", NULL,
     "An ordered collection you can change, and the function that makes one.\n"
     "\n"
     "list(x) makes a new list from the items of x, such as the characters\n"
     "of a str or the numbers of a range. With no argument it makes an empty\n"
     "list. A list is written with square brackets.\n"
     "\n"
     "nya> list(\"abc\")\n"
     "[\"a\", \"b\", \"c\"]\n"
     "nya> list(range(3))\n"
     "[0, 1, 2]\n"
     "nya> list()\n"
     "[]\n"
     "nya> [1, 2, 3][0]\n"
     "1\n"
     "\n"
     "Things you can do with a list, such as append, are listed under\n"
     "help(list)."},

    {"tuple", NULL,
     "An ordered collection that can't be changed, and the function that makes\n"
     "one.\n"
     "\n"
     "tuple(x) makes a tuple from the items of x. A tuple is written with\n"
     "round brackets. A tuple of two things is often called a pair.\n"
     "\n"
     "nya> tuple([1, 2])\n"
     "(1, 2)\n"
     "nya> tuple(\"ab\")\n"
     "(\"a\", \"b\")\n"
     "nya> (1, 2, 3)[1]\n"
     "2"},

    {"dict", NULL,
     "A collection of key and value pairs, and the function that makes one.\n"
     "\n"
     "A dict looks things up by key, like a phone book. dict() makes an\n"
     "empty one. dict(pairs) takes a list of [key, value] pairs or another\n"
     "dict, and dict(name=value) uses the names as keys.\n"
     "\n"
     "nya> dict([[\"a\", 1], [\"b\", 2]])\n"
     "{\"a\": 1, \"b\": 2}\n"
     "nya> dict(a=1, b=2)\n"
     "{\"a\": 1, \"b\": 2}\n"
     "nya> {\"cat\": \"meow\"}[\"cat\"]\n"
     "\"meow\"\n"
     "\n"
     "A missing key is a KeyError. Pairs that are not two items long are a\n"
     "ValueError: dict() needs pairs with exactly 2 items, got 3."},

    {"set", NULL,
     "A collection with no repeats and no order, and the function that makes\n"
     "one.\n"
     "\n"
     "set(x) keeps each different item of x once. With no argument it makes\n"
     "an empty set. A set with items is written with curly brackets.\n"
     "\n"
     "nya> set([1, 2, 2, 3])\n"
     "{1, 2, 3}\n"
     "nya> set()\n"
     "set()\n"
     "nya> 2 in {1, 2, 3}\n"
     "awake"},

    {"range", NULL,
     "A run of whole numbers, and the function that makes one.\n"
     "\n"
     "range(stop) counts from 0 up to just before stop. range(start, stop)\n"
     "begins at start, and range(start, stop, step) jumps by step, which can\n"
     "be negative. The last number is never included. It is most often used\n"
     "in a for loop. Use list(range(...)) to see all of the numbers.\n"
     "\n"
     "nya> range(5)\n"
     "0..<5\n"
     "nya> list(range(5))\n"
     "[0, 1, 2, 3, 4]\n"
     "nya> list(range(2, 10, 3))\n"
     "[2, 5, 8]\n"
     "nya> list(range(5, 0, -2))\n"
     "[5, 3, 1]\n"
     "nya> len(range(10))\n"
     "10\n"
     "\n"
     "The bounds must be whole numbers: range(1.5) is a TypeError: Range\n"
     "bounds must be whole numbers, got float."},

    {"function", NULL,
     "The type of everything you can call: your own thinks, kittens and the\n"
     "built-in functions.\n"
     "\n"
     "A think is a named function you write; a kitten is a small one\n"
     "without a name. Calling one runs its code and gives back its result.\n"
     "\n"
     "nya> type(len)\n"
     "<type function>\n"
     "nya> think double(x):\n"
     "...     bring_back x * 2\n"
     "...\n"
     "nya> double(21)\n"
     "42\n"
     "nya> type(double)\n"
     "<type function>\n"
     "nya> type(kitten(x): x + 1)\n"
     "<type function>\n"
     "\n"
     "help(double) shows the signature of one of your own functions."},

    {"file", NULL,
     "The type of an open file, which open() gives back.\n"
     "\n"
     "A file has the methods read(), read_line(), lines(), write(text) and\n"
     "close(). Use with so that it is closed for you at the end. You can\n"
     "also loop over a file to get its lines one by one.\n"
     "\n"
     "    with open(\"notes.txt\") as f:\n"
     "        for line in f:\n"
     "            purr(line)\n"
     "\n"
     "Using a closed file is a ValueError: The file is closed."},

    {"iterator", NULL,
     "The type of what iter() gives back: a thing that hands out items one at\n"
     "a time.\n"
     "\n"
     "Make one with iter(items), then call next(it) to get the items one by\n"
     "one. When no items are left, next(it) is a StopIteration error, unless\n"
     "you gave next() a default.\n"
     "\n"
     "nya> type(iter([1, 2]))\n"
     "<type iterator>\n"
     "nya> cat it = iter(\"ab\")\n"
     "nya> next(it)\n"
     "\"a\""},

    {"generator", NULL,
     "The type of a function that gives out values one at a time using drop.\n"
     "\n"
     "A think that uses drop is a generator. Calling it does not run it yet;\n"
     "each next() runs it up to the next drop, then pauses. A for loop does\n"
     "the next() calls for you.\n"
     "\n"
     "nya> think count_up():\n"
     "...     drop 1\n"
     "...     drop 2\n"
     "...\n"
     "nya> cat g = count_up()\n"
     "nya> type(g)\n"
     "<type generator>\n"
     "nya> next(g)\n"
     "1\n"
     "nya> list(count_up())\n"
     "[1, 2]\n"
     "\n"
     "A generator has a close() method to stop it early."},

    {"breed", NULL,
     "The type of a breed: a fixed set of named choices that you define with\n"
     "breed.\n"
     "\n"
     "Each variant is a named value, such as Color.RED. A variant can also\n"
     "carry extra data. Use match to tell the variants apart.\n"
     "\n"
     "nya> breed Color:\n"
     "...     RED\n"
     "...     GREEN\n"
     "...\n"
     "nya> type(Color)\n"
     "<type breed>\n"
     "nya> Color.RED\n"
     "Color.RED\n"
     "nya> type(Color.RED) == Color\n"
     "awake"},

    {"zoom", NULL,
     "The type of a zoom call: what you get by calling a zoom think function.\n"
     "\n"
     "Nothing runs yet. Use wait_for inside another zoom think to run it and\n"
     "get its result.\n"
     "\n"
     "nya> zoom think f(n):\n"
     "...     bring_back n\n"
     "...\n"
     "nya> type(f(1))\n"
     "<type zoom>"},

    {"module", NULL,
     "The type of a module: a bundle of ready-made tools that you adopt.\n"
     "\n"
     "adopt math makes the math module available. help(math) shows what is\n"
     "inside it, and help(\"modules\") lists the modules that come with\n"
     "Nyathon.\n"
     "\n"
     "nya> adopt math\n"
     "nya> type(math)\n"
     "<type module>"},

    {"Error", NULL,
     "The parent of all errors. Catch it to handle any error, or make your own\n"
     "errors from it.\n"
     "\n"
     "When something goes wrong, Nyathon hisses an error. Put the risky code\n"
     "in investigate, and catch the error. The error's message says what\n"
     "happened.\n"
     "\n"
     "nya> investigate:\n"
     "...     hiss Error(\"boom\")\n"
     "... catch Error as e:\n"
     "...     purr(\"caught:\", e.message)\n"
     "...\n"
     "caught: boom\n"
     "\n"
     "Make your own kind of error with a clan, and catch it by its name:\n"
     "\n"
     "nya> clan TooHot(Error):\n"
     "...     nap\n"
     "...\n"
     "nya> investigate:\n"
     "...     hiss TooHot(\"the soup is too hot\")\n"
     "... catch TooHot as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "the soup is too hot\n"
     "\n"
     "If an error is not caught, the program stops and prints it."},

    {"SyntaxError", NULL,
     "Raised when the code is not written the way Nyathon expects.\n"
     "\n"
     "A mistake in the main program (or a line typed in the REPL) is found\n"
     "before anything runs, so it can't be caught with catch. A mistake in\n"
     "a file you adopt is raised when you adopt it, and catch can catch it.\n"
     "The message says what was expected, and points at the place.\n"
     "Examples are a missing colon, an unclosed bracket, or the habit\n"
     "words from other languages: Nyathon uses 'bring_back' instead of\n"
     "'return'."},

    {"NameError", NULL,
     "Raised when you use a name that does not exist.\n"
     "\n"
     "Often a typo, or a variable used before it was made with cat.\n"
     "\n"
     "nya> investigate:\n"
     "...     zzz\n"
     "... catch NameError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Undefined variable 'zzz'."},

    {"TypeError", NULL,
     "Raised when a value is the wrong kind for what you are doing with it.\n"
     "\n"
     "For example, adding text to a number.\n"
     "\n"
     "nya> investigate:\n"
     "...     \"a\" + 1\n"
     "... catch TypeError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Can't use '+' with str and int."},

    {"ValueError", NULL,
     "Raised when a value is the right kind but a bad value.\n"
     "\n"
     "For example, turning text that is not a number into an int.\n"
     "\n"
     "nya> investigate:\n"
     "...     int(\"abc\")\n"
     "... catch ValueError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Can't turn \"abc\" into an int.\n"
     "\n"
     "JSONError, RegexError and StatisticsError are kinds of ValueError, so\n"
     "catching ValueError catches them too."},

    {"IndexError", NULL,
     "Raised when you ask a list, tuple or str for a position that is not\n"
     "there.\n"
     "\n"
     "Positions start at 0, so a list of 2 items has positions 0 and 1.\n"
     "\n"
     "nya> investigate:\n"
     "...     [1, 2][5]\n"
     "... catch IndexError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Index 5 is out of range for a list of length 2."},

    {"KeyError", NULL,
     "Raised when you look up a key that is not in a dict.\n"
     "\n"
     "nya> investigate:\n"
     "...     {\"a\": 1}[\"b\"]\n"
     "... catch KeyError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Key \"b\" isn't in the dict."},

    {"AttributeError", NULL,
     "Raised when a value has no part (method or field) with that name.\n"
     "\n"
     "Often a typo in a method name.\n"
     "\n"
     "nya> investigate:\n"
     "...     (5).foo\n"
     "... catch AttributeError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "int has no attribute 'foo'."},

    {"ZeroDivisionError", NULL,
     "Raised when you divide by zero.\n"
     "\n"
     "This covers / and % and the other division operators.\n"
     "\n"
     "nya> investigate:\n"
     "...     1 / 0\n"
     "... catch ZeroDivisionError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Division by zero."},

    {"OverflowError", NULL,
     "Raised when a whole number grows too big to store.\n"
     "\n"
     "A whole number in Nyathon can be as large as 9223372036854775807.\n"
     "\n"
     "nya> investigate:\n"
     "...     9223372036854775807 + 1\n"
     "... catch OverflowError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Integer overflow in +."},

    {"RecursionError", NULL,
     "Raised when a function calls itself too many times without stopping.\n"
     "\n"
     "The message is: Too much recursion (more than 3000 calls deep; 3000\n"
     "is the default limit). Make sure a function that calls itself has a\n"
     "case where it stops and gives back a result."},

    {"ImportError", NULL,
     "Raised when adopt can't find the module you asked for.\n"
     "\n"
     "The message starts with: no module named 'x'. It then lists the places\n"
     "that were searched. Check the spelling, and use help(\"modules\") to see\n"
     "the modules that come with Nyathon."},

    {"FileError", NULL,
     "Raised when a file can't be opened, read or written.\n"
     "\n"
     "For example, opening a file that does not exist.\n"
     "\n"
     "nya> investigate:\n"
     "...     open(\"no_such_file.txt\")\n"
     "... catch FileError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Can't open 'no_such_file.txt' (No such file or directory)."},

    {"InsistError", NULL,
     "Raised by insist when the condition you insisted on is not true.\n"
     "\n"
     "insist CONDITION stops the program if the condition is asleep. You can\n"
     "add your own message after a comma.\n"
     "\n"
     "nya> investigate:\n"
     "...     insist 1 == 2\n"
     "... catch InsistError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Insist failed: 1 == 2\n"
     "nya> investigate:\n"
     "...     insist 1 == 2, \"math broke\"\n"
     "... catch InsistError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "math broke"},

    {"MatchError", NULL,
     "Raised when a match has no case for the value it was given.\n"
     "\n"
     "Add a case for every value you expect, or a last case _ that takes\n"
     "anything.\n"
     "\n"
     "nya> think m(x):\n"
     "...     bring_back match x:\n"
     "...         case 1 => \"one\"\n"
     "...\n"
     "nya> investigate:\n"
     "...     m(2)\n"
     "... catch MatchError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "No case matched int 2."},

    {"StopIteration", NULL,
     "Raised by next() when an iterator has no items left.\n"
     "\n"
     "A for loop catches this for you. When calling next() yourself, give it\n"
     "a default to avoid the error.\n"
     "\n"
     "nya> cat it = iter([])\n"
     "nya> investigate:\n"
     "...     next(it)\n"
     "... catch StopIteration as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "The iterator has no more items."},

    {"JSONError", NULL,
     "Raised by the json module when text is not valid JSON or a value can't\n"
     "be turned into it.\n"
     "\n"
     "It is a kind of ValueError. An error from parse has line and column\n"
     "attributes that say where the text went wrong (both are void for errors\n"
     "from stringify).\n"
     "\n"
     "nya> adopt json\n"
     "nya> investigate:\n"
     "...     json.parse(\"[1,\")\n"
     "... catch JSONError as e:\n"
     "...     purr(e.message)\n"
     "...     purr(e.line, e.column)\n"
     "...\n"
     "Unexpected end of JSON text (line 1, column 4).\n"
     "1 4"},

    {"RegexError", NULL,
     "Raised by the regex module when a pattern is not valid or is too slow\n"
     "to run.\n"
     "\n"
     "It is a kind of ValueError. A flags number that is not made of\n"
     "IGNORE_CASE, MULTILINE and DOTALL is a plain ValueError instead.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> investigate:\n"
     "...     regex.compile(r\"a{3,2}\")\n"
     "... catch RegexError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Bad repeat range '{3,2}' (position 1)."},

    {"StatisticsError", NULL,
     "Raised by the statistics module when it can't work out an answer.\n"
     "\n"
     "For example, the mean of no numbers. It is a kind of ValueError.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> investigate:\n"
     "...     statistics.mean([])\n"
     "... catch StatisticsError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "statistics.mean() needs at least one value."},

    {"CancelledError", NULL,
     "Raised when you wait for a task that was cancelled.\n"
     "\n"
     "The cancelled task itself is stopped by a signal that no catch can\n"
     "stop; only whoever waits for it (wait_for task, task.result()) gets\n"
     "the CancelledError, and can catch it. It is a kind of Error.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think doze():\n"
     "...     wait_for zoomies.sleep(5)\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(doze())\n"
     "...     t.cancel()\n"
     "...     investigate:\n"
     "...         wait_for t\n"
     "...     catch CancelledError as e:\n"
     "...         purr(e.message)\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "The task 'doze' was cancelled."},

    {"TimeoutError", NULL,
     "Raised by wait_for zoomies.timeout(...) when the zoom call or task did\n"
     "not finish in time.\n"
     "\n"
     "The slow one is cancelled first and its cleanup finishes, then you get\n"
     "the TimeoutError. It is a kind of Error.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think doze():\n"
     "...     wait_for zoomies.sleep(5)\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     investigate:\n"
     "...         wait_for zoomies.timeout(doze(), 0.01)\n"
     "...     catch TimeoutError as e:\n"
     "...         purr(e.message)\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "doze didn't finish within 0.01 seconds."},

    {NULL, NULL, NULL}};
