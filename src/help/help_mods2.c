/* help text: modules filesystem, collections, statistics, json, regex, testing and gui:
 * each module, every function, constant and error clan, and the handle types (Stack, Queue, Regex,
 * Match, gui.Window, Button, Label, TextBox, Event) with their methods and attributes. First
 * sentence says what it does (shown in lists); examples are `nya> ` lines checked by
 * `nyathon --help-examples`. Examples that touch the real filesystem, use the testing module or
 * need a visible window are indented prose, not checked. */
#include "help.h"

const HelpEntry help_mods2[] = {
    {"filesystem", NULL,
     "The filesystem module: read, write, copy, move and delete files and\n"
     "folders, and look at the current folder.\n"
     "\n"
     "Bring it in with adopt filesystem, then call its tools as\n"
     "filesystem.NAME. A file is a named piece of stored text, and a folder\n"
     "is a place that holds files and other folders. Text is read as UTF-8,\n"
     "a leading byte-order mark is skipped, and Windows line endings (CRLF)\n"
     "become plain newlines. When something goes wrong you get a FileError\n"
     "such as: Can't read 'zz.txt' (not found).\n"
     "\n"
     "These examples change real files, so they are shown indented and help\n"
     "does not run them. Try them in a scratch folder you don't mind\n"
     "changing.\n"
     "\n"
     "    adopt filesystem\n"
     "    filesystem.write_text(\"note.txt\", \"hello\")\n"
     "    filesystem.read_text(\"note.txt\")    # \"hello\"\n"
     "\n"
     "Deleting and moving folders refuses your home folder, a drive root and\n"
     "the folder you are running in, to keep you safe."},

    {"filesystem.exists", "filesystem.exists(p)",
     "Tells whether anything (a file or a folder) is at the path p.\n"
     "\n"
     "You get awake or asleep, and a missing path is not an error. p must be\n"
     "a str, or you get a TypeError: filesystem.exists() argument 'p' must be\n"
     "a str, got int.\n"
     "\n"
     "    filesystem.exists(\"note.txt\")    # awake if the file is there"},

    {"filesystem.is_file", "filesystem.is_file(p)",
     "Tells whether the path p is a file (and not a folder).\n"
     "\n"
     "A path that is missing gives asleep, not an error.\n"
     "\n"
     "    filesystem.is_file(\"note.txt\")    # awake for a file\n"
     "    filesystem.is_file(\"photos\")      # asleep for a folder"},

    {"filesystem.is_dir", "filesystem.is_dir(p)",
     "Tells whether the path p is a folder (and not a file).\n"
     "\n"
     "A path that is missing gives asleep, not an error.\n"
     "\n"
     "    filesystem.is_dir(\"photos\")    # awake for a folder"},

    {"filesystem.read_text", "filesystem.read_text(p)",
     "Reads the whole file at the path p and gives its text as one str.\n"
     "\n"
     "A leading byte-order mark is dropped and CRLF line endings become LF.\n"
     "A missing file is a FileError: Can't read 'zz.txt' (not found). A\n"
     "folder is a FileError: Can't read 'photos' (is a folder). A file that\n"
     "is not valid UTF-8 text is a FileError too, ending in (not valid\n"
     "UTF-8 text).\n"
     "\n"
     "    filesystem.read_text(\"note.txt\")    # \"hello\""},

    {"filesystem.write_text", "filesystem.write_text(p, text)",
     "Writes the str text into the file at p, replacing what was there.\n"
     "\n"
     "The file is made if it is missing, but its folder must exist, or you\n"
     "get a FileError: Can't write 'zz/a.txt' (not found). text must be a\n"
     "str: write_text(\"a.txt\", 5) is a TypeError. Use append_text to add to\n"
     "the end instead. This changes a real file, so be careful with p.\n"
     "\n"
     "    filesystem.write_text(\"note.txt\", \"one\\n\")"},

    {"filesystem.append_text", "filesystem.append_text(p, text)",
     "Adds the str text to the end of the file at p, keeping what is there.\n"
     "\n"
     "The file is made if it is missing. Nothing is added between the old\n"
     "and the new text, so put a \"\\n\" at the end if you want separate lines.\n"
     "\n"
     "    filesystem.append_text(\"note.txt\", \"two\\n\")\n"
     "    filesystem.read_text(\"note.txt\")    # \"one\\ntwo\\n\""},

    {"filesystem.read_lines", "filesystem.read_lines(p)",
     "Reads the file at p and gives a list of its lines, without the \"\\n\".\n"
     "\n"
     "A final newline does not make an extra empty line. The rules are the\n"
     "same as for read_text, so a missing file is a FileError: Can't read\n"
     "'zz.txt' (not found).\n"
     "\n"
     "    filesystem.read_lines(\"note.txt\")    # [\"one\", \"two\"]"},

    {"filesystem.create", "filesystem.create(p)",
     "Makes a new empty file at p and gives back nothing.\n"
     "\n"
     "It never touches a file that already exists: that is a FileError:\n"
     "Can't create 'note.txt' (already exists). Use write_text to replace\n"
     "the text of an existing file.\n"
     "\n"
     "    filesystem.create(\"empty.txt\")"},

    {"filesystem.delete", "filesystem.delete(p)",
     "Deletes the file at p for good (there is no recycle bin).\n"
     "\n"
     "It only deletes files. A folder is a FileError: Can't delete 'photos'\n"
     "(is a folder; use filesystem.remove_dir). A missing file is a\n"
     "FileError: Can't delete 'zz' (not found).\n"
     "\n"
     "    filesystem.delete(\"empty.txt\")"},

    {"filesystem.make_dir", "filesystem.make_dir(p, parents=awake)",
     "Makes a new folder at p, and with parents=awake also any folders\n"
     "missing above it.\n"
     "\n"
     "A folder that is already there is fine. With parents=asleep a missing\n"
     "parent is a FileError: Can't make folder 'a/b' (not found).\n"
     "\n"
     "    filesystem.make_dir(\"photos/cats/2026\")"},

    {"filesystem.remove_dir", "filesystem.remove_dir(p, recursive=asleep)",
     "Removes the folder p, which must be empty unless recursive=awake.\n"
     "\n"
     "A folder with things in it is a FileError: Can't remove folder 'photos'\n"
     "(not empty; pass recursive=awake to delete everything in it). With\n"
     "recursive=awake everything inside goes too, for good. It refuses your\n"
     "home folder, a drive root, the folder you are running in and any\n"
     "folder above them, with a message such as: Refusing to delete\n"
     "'p': it is a drive root or your home folder.\n"
     "\n"
     "    filesystem.remove_dir(\"photos/cats/2026\")"},

    {"filesystem.list_dir", "filesystem.list_dir(p)",
     "Gives a sorted list of the names inside the folder p.\n"
     "\n"
     "Only the names are given, not the paths. A missing folder is a\n"
     "FileError: Can't list 'zz' (not found), and a file is a FileError:\n"
     "Can't list 'a.txt' (not a folder).\n"
     "\n"
     "    filesystem.list_dir(\"photos\")    # [\"cats\", \"dogs\"]"},

    {"filesystem.copy", "filesystem.copy(src, dst)",
     "Copies the file src to the new path dst, replacing dst if it exists.\n"
     "\n"
     "Only files can be copied: a folder is a FileError: Can't copy 'photos'\n"
     "(is a folder; only files can be copied). Copying a file onto itself is\n"
     "a FileError too.\n"
     "\n"
     "    filesystem.copy(\"note.txt\", \"backup.txt\")"},

    {"filesystem.move", "filesystem.move(src, dst)",
     "Moves (or renames) src to the path dst, replacing a file already there.\n"
     "\n"
     "It works for files and folders. A missing src is a FileError: Can't\n"
     "move 'a' to 'b' (not found). Like remove_dir it refuses your home\n"
     "folder, a drive root and the folder you are running in.\n"
     "\n"
     "    filesystem.move(\"backup.txt\", \"old_backup.txt\")"},

    {"filesystem.info", "filesystem.info(p)",
     "Gives a dict of facts about the path p: size, modified, created,\n"
     "is_dir and is_file.\n"
     "\n"
     "size is in bytes, and modified and created are times in seconds since\n"
     "1970 (the same kind of number as time.now()). A missing path is a\n"
     "FileError: Can't get info about 'zz' (not found).\n"
     "\n"
     "    filesystem.info(\"note.txt\")[\"size\"]    # 8"},

    {"filesystem.size", "filesystem.size(p)",
     "Gives the size of the path p in bytes, as a whole number.\n"
     "\n"
     "A missing path is a FileError: Can't get info about 'zz' (not found).\n"
     "\n"
     "    filesystem.size(\"note.txt\")    # 8"},

    {"filesystem.cwd", "filesystem.cwd()",
     "Gives the current folder, the one relative paths start from, as a str.\n"
     "\n"
     "The answer depends on where the program was started, so it is\n"
     "different on every computer.\n"
     "\n"
     "    filesystem.cwd()    # such as \"C:\\Users\\Cat\\projects\""},

    {"filesystem.chdir", "filesystem.chdir(p)",
     "Changes the current folder to p, so relative paths start there.\n"
     "\n"
     "A missing folder is a FileError: Can't change to folder 'zz' (not\n"
     "found). Importing modules is not affected: adopt still looks in the\n"
     "folder of the file that asks.\n"
     "\n"
     "    filesystem.chdir(\"photos\")"},

    {"filesystem.join", "filesystem.join(*parts)",
     "Glues the parts into one path with the right separator between them.\n"
     "\n"
     "It is the same tool as path.join. Every part must be a str.\n"
     "\n"
     "nya> adopt filesystem\n"
     "nya> len(filesystem.join(\"a\", \"b\"))\n"
     "3"},

    {"filesystem.absolute", "filesystem.absolute(p)",
     "Gives the full path of p, starting from the top of the disk.\n"
     "\n"
     "It is the same tool as path.absolute. A relative path is placed inside\n"
     "the current folder, so the answer depends on where the program runs.\n"
     "\n"
     "nya> adopt filesystem\n"
     "nya> filesystem.absolute(\"cat.png\").ends_with(\"cat.png\")\n"
     "awake"},

    {"collections", NULL,
     "The collections module: tools for lists and other collections, plus the\n"
     "Stack and Queue types.\n"
     "\n"
     "Every function takes the collection first and accepts any list, tuple,\n"
     "set, dict, string or range. The answer is a new list (or dict or\n"
     "tuple); your original is never changed. Bring the module in with adopt\n"
     "collections and call its tools as collections.NAME.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.unique([3, 1, 3, 2, 1])\n"
     "[3, 1, 2]\n"
     "nya> cat s = collections.Stack([1, 2])\n"
     "nya> s.push(3)\n"
     "nya> s.pop()\n"
     "3"},

    {"collections.sort", "collections.sort(xs, key=void, reverse=asleep)",
     "Gives a new sorted list of the items of xs, smallest first.\n"
     "\n"
     "With key=a function, each item is judged by what the function gives\n"
     "back for it. With reverse=awake, biggest first. Items that can't be\n"
     "compared are a TypeError: Can't compare str and int with '<'. Items of\n"
     "equal rank keep their order.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.sort([3, 1, 2], reverse=awake)\n"
     "[3, 2, 1]\n"
     "nya> collections.sort([\"bb\", \"a\", \"ccc\"], key=len)\n"
     "[\"a\", \"bb\", \"ccc\"]"},

    {"collections.reverse", "collections.reverse(xs)",
     "Gives a new list with the items of xs in the opposite order.\n"
     "\n"
     "Unlike the list's own reverse, it works on any collection and keeps\n"
     "the original unchanged.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.reverse(\"abc\")\n"
     "[\"c\", \"b\", \"a\"]"},

    {"collections.count", "collections.count(xs, value)",
     "Counts how many items of xs are equal to value.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.count(\"banana\", \"a\")\n"
     "3"},

    {"collections.counter", "collections.counter(xs)",
     "Counts every different item of xs and gives a dict of item to count.\n"
     "\n"
     "The items must be hashable (able to be dict keys), so lists inside xs\n"
     "are a TypeError: unhashable type: 'list'. The keys come in the order\n"
     "they were first seen.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.counter(\"banana\")\n"
     "{\"b\": 1, \"a\": 3, \"n\": 2}"},

    {"collections.filter", "collections.filter(xs, fn)",
     "Gives a new list of the items of xs for which fn gives back awake.\n"
     "\n"
     "fn is called with one item at a time. A value that is not a function\n"
     "is a TypeError: collections.filter() argument 'fn' must be a function,\n"
     "got int.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.filter([1, 2, 3, 4], kitten(x): x % 2 == 0)\n"
     "[2, 4]"},

    {"collections.map", "collections.map(xs, fn)",
     "Gives a new list of what fn gives back for each item of xs.\n"
     "\n"
     "fn is called with one item at a time. A value that is not a function\n"
     "is a TypeError: collections.map() argument 'fn' must be a function,\n"
     "got int.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.map(1..3, kitten(x): x * 10)\n"
     "[10, 20, 30]"},

    {"collections.reduce", "collections.reduce(xs, fn, start)",
     "Folds xs into one value by calling fn(total, item) for each item.\n"
     "\n"
     "Without start, the first item is the first total. With start, the\n"
     "start value is. An empty xs with no start is a ValueError:\n"
     "collections.reduce() of an empty collection needs a start value.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.reduce([1, 2, 3], kitten(a, b): a + b)\n"
     "6\n"
     "nya> collections.reduce([], kitten(a, b): a + b, start=0)\n"
     "0"},

    {"collections.find", "collections.find(xs, fn)",
     "Gives the first item of xs for which fn gives back awake, or void.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.find([1, 5, 7], kitten(x): x > 4)\n"
     "5\n"
     "nya> purr(collections.find([1], kitten(x): x > 4))\n"
     "void"},

    {"collections.index_of", "collections.index_of(xs, value)",
     "Gives the position of the first item of xs equal to value, or -1.\n"
     "\n"
     "Positions start at 0.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.index_of([\"a\", \"b\"], \"b\")\n"
     "1\n"
     "nya> collections.index_of([\"a\"], \"z\")\n"
     "-1"},

    {"collections.unique", "collections.unique(xs)",
     "Gives a new list of the items of xs with the repeats removed.\n"
     "\n"
     "The first of each kind stays, in the original order. The items must be\n"
     "hashable, so lists inside xs are a TypeError: unhashable type: 'list'.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.unique([3, 1, 3, 2, 1])\n"
     "[3, 1, 2]"},

    {"collections.flatten", "collections.flatten(xs)",
     "Gives a new list with the lists inside xs opened up, one level deep.\n"
     "\n"
     "Strings stay whole and items that are not collections are kept as\n"
     "they are.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.flatten([[1, 2], [3], 4])\n"
     "[1, 2, 3, 4]\n"
     "nya> collections.flatten([\"ab\", [1, [2]]])\n"
     "[\"ab\", 1, [2]]"},

    {"collections.chunk", "collections.chunk(xs, size)",
     "Cuts xs into a list of smaller lists, each with size items.\n"
     "\n"
     "The last one may be shorter. A size below 1 is a ValueError:\n"
     "collections.chunk() needs size >= 1, got 0.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.chunk(1..5, 2)\n"
     "[[1, 2], [3, 4], [5]]"},

    {"collections.group_by", "collections.group_by(xs, key)",
     "Sorts the items of xs into groups: a dict of key to list of items.\n"
     "\n"
     "key is a function called with each item; the items that give the same\n"
     "answer end up in the same list.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.group_by([\"ant\", \"bee\", \"ape\"], kitten(w): w[0])\n"
     "{\"a\": [\"ant\", \"ape\"], \"b\": [\"bee\"]}"},

    {"collections.partition", "collections.partition(xs, fn)",
     "Splits xs in two: a tuple of (items where fn is awake, the rest).\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.partition(1..5, kitten(x): x > 3)\n"
     "([4, 5], [1, 2, 3])"},

    {"collections.take", "collections.take(xs, n)",
     "Gives a new list of the first n items of xs.\n"
     "\n"
     "If xs has fewer than n items you get them all. A negative n is a\n"
     "ValueError: collections.take() needs n >= 0, got -1.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.take(1..5, 2)\n"
     "[1, 2]"},

    {"collections.skip", "collections.skip(xs, n)",
     "Gives a new list of xs without its first n items.\n"
     "\n"
     "A negative n is a ValueError: collections.skip() needs n >= 0, got -1.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.skip(1..5, 3)\n"
     "[4, 5]"},

    {"collections.min_by", "collections.min_by(xs, key)",
     "Gives the item of xs whose key(item) is the smallest.\n"
     "\n"
     "If several tie, the first one wins. An empty xs is a ValueError:\n"
     "collections.min_by() of an empty collection.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.min_by([\"ccc\", \"a\", \"bb\"], len)\n"
     "\"a\""},

    {"collections.max_by", "collections.max_by(xs, key)",
     "Gives the item of xs whose key(item) is the biggest.\n"
     "\n"
     "If several tie, the first one wins. An empty xs is a ValueError:\n"
     "collections.max_by() of an empty collection.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.max_by([\"ccc\", \"a\", \"bb\"], len)\n"
     "\"ccc\""},

    {"collections.Stack", NULL,
     "A stack: a pile where the last thing you put on is the first one you\n"
     "take off.\n"
     "\n"
     "Make one with collections.Stack(), or with collections.Stack(items) to\n"
     "start with the items of any collection (the last item is the top). Its\n"
     "methods are push, pop, peek, is_empty and size.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat s = collections.Stack([1, 2])\n"
     "nya> s\n"
     "Stack([1, 2])\n"
     "nya> s.push(3)\n"
     "nya> s.pop()\n"
     "3"},

    {"collections.Stack.push", "collections.Stack.push(value)",
     "Puts value on the top of the stack and gives back nothing.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat s = collections.Stack()\n"
     "nya> s.push(\"a\")\n"
     "nya> s.size()\n"
     "1"},

    {"collections.Stack.pop", "collections.Stack.pop()",
     "Takes the top item off the stack and gives it back.\n"
     "\n"
     "An empty stack is an IndexError: Can't pop from an empty Stack.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat s = collections.Stack([1, 2])\n"
     "nya> s.pop()\n"
     "2\n"
     "nya> s\n"
     "Stack([1])"},

    {"collections.Stack.peek", "collections.Stack.peek()",
     "Gives the top item of the stack without taking it off.\n"
     "\n"
     "An empty stack is an IndexError: Can't peek at an empty Stack.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat s = collections.Stack([1, 2])\n"
     "nya> s.peek()\n"
     "2\n"
     "nya> s.size()\n"
     "2"},

    {"collections.Stack.is_empty", "collections.Stack.is_empty()",
     "Tells whether the stack has no items: awake or asleep.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.Stack().is_empty()\n"
     "awake"},

    {"collections.Stack.size", "collections.Stack.size()",
     "Gives how many items are in the stack.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.Stack([5, 6]).size()\n"
     "2"},

    {"collections.Queue", NULL,
     "A queue: a line where the first thing in is the first one out, like\n"
     "people waiting at a till.\n"
     "\n"
     "Make one with collections.Queue(), or with collections.Queue(items) to\n"
     "start with the items of any collection (the first item is at the\n"
     "front). Its methods are enqueue, dequeue, peek, is_empty and size.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat q = collections.Queue([\"a\", \"b\"])\n"
     "nya> q\n"
     "Queue([\"a\", \"b\"])\n"
     "nya> q.enqueue(\"c\")\n"
     "nya> q.dequeue()\n"
     "\"a\""},

    {"collections.Queue.enqueue", "collections.Queue.enqueue(value)",
     "Adds value to the back of the queue and gives back nothing.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat q = collections.Queue()\n"
     "nya> q.enqueue(\"a\")\n"
     "nya> q.size()\n"
     "1"},

    {"collections.Queue.dequeue", "collections.Queue.dequeue()",
     "Takes the item at the front off the queue and gives it back.\n"
     "\n"
     "An empty queue is an IndexError: Can't dequeue from an empty Queue.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat q = collections.Queue([1, 2])\n"
     "nya> q.dequeue()\n"
     "1\n"
     "nya> q\n"
     "Queue([2])"},

    {"collections.Queue.peek", "collections.Queue.peek()",
     "Gives the item at the front of the queue without taking it off.\n"
     "\n"
     "An empty queue is an IndexError: Can't peek at an empty Queue.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> cat q = collections.Queue([1, 2])\n"
     "nya> q.peek()\n"
     "1\n"
     "nya> q.size()\n"
     "2"},

    {"collections.Queue.is_empty", "collections.Queue.is_empty()",
     "Tells whether the queue has no items: awake or asleep.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.Queue().is_empty()\n"
     "awake"},

    {"collections.Queue.size", "collections.Queue.size()",
     "Gives how many items are in the queue.\n"
     "\n"
     "nya> adopt collections\n"
     "nya> collections.Queue([5, 6]).size()\n"
     "2"},

    {"statistics", NULL,
     "The statistics module: averages and spread for a collection of numbers.\n"
     "\n"
     "Bring it in with adopt statistics. Each tool takes any collection of\n"
     "numbers (a list, tuple, range and so on). The results of mean, median,\n"
     "variance and stdev are always floats. Asking for an answer from no\n"
     "numbers is a StatisticsError, a kind of ValueError.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.mean([1, 2, 3, 4])\n"
     "2.5\n"
     "nya> statistics.median([5, 1, 3])\n"
     "3.0\n"
     "nya> statistics.mode([1, 2, 2, 3])\n"
     "2"},

    {"statistics.mean", "statistics.mean(xs)",
     "Gives the average of the numbers in xs: their sum divided by how many.\n"
     "\n"
     "The answer is a float. No numbers is a StatisticsError:\n"
     "statistics.mean() needs at least one value. A non-number is a\n"
     "TypeError: statistics.mean() needs numbers, got str \"a\".\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.mean([1, 2, 3, 4])\n"
     "2.5"},

    {"statistics.median", "statistics.median(xs)",
     "Gives the middle number of xs once they are lined up in order.\n"
     "\n"
     "With an even count it is the average of the two middle ones. The\n"
     "answer is a float.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.median([5, 1, 3])\n"
     "3.0\n"
     "nya> statistics.median([1, 2, 3, 4])\n"
     "2.5"},

    {"statistics.mode", "statistics.mode(xs)",
     "Gives the value that appears most often in xs.\n"
     "\n"
     "If several values tie, the one seen first wins (use multimode to get\n"
     "them all). The values can be anything hashable, not just numbers. No\n"
     "values is a StatisticsError: statistics.mode() needs at least one\n"
     "value.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.mode([1, 2, 2, 3])\n"
     "2\n"
     "nya> statistics.mode([\"a\", \"b\", \"b\"])\n"
     "\"b\""},

    {"statistics.multimode", "statistics.multimode(xs)",
     "Gives a list of every value that appears the most often in xs.\n"
     "\n"
     "They come in the order first seen. An empty collection gives [].\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.multimode([1, 2, 2, 3, 3])\n"
     "[2, 3]"},

    {"statistics.min", "statistics.min(xs)",
     "Gives the smallest value in xs.\n"
     "\n"
     "It takes one collection, like the other tools here. No values is a\n"
     "StatisticsError: statistics.min() needs at least one value.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.min([4, 2, 9])\n"
     "2"},

    {"statistics.max", "statistics.max(xs)",
     "Gives the biggest value in xs.\n"
     "\n"
     "No values is a StatisticsError: statistics.max() needs at least one\n"
     "value.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.max([4, 2, 9])\n"
     "9"},

    {"statistics.variance", "statistics.variance(xs, population=asleep)",
     "Measures how spread out the numbers of xs are, as the average squared\n"
     "distance from their mean.\n"
     "\n"
     "By default xs is treated as a sample, which needs at least two values,\n"
     "or you get a StatisticsError: statistics.variance() needs at least two\n"
     "values (or population=awake). Pass population=awake when xs is\n"
     "everything there is. The answer is a float.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.variance([2, 4, 4, 4, 5, 5, 7, 9])\n"
     "4.571428571428571\n"
     "nya> statistics.variance([2, 4, 4, 4, 5, 5, 7, 9], population=awake)\n"
     "4.0"},

    {"statistics.stdev", "statistics.stdev(xs, population=asleep)",
     "Measures how spread out the numbers of xs are, in the same units as xs.\n"
     "\n"
     "It is the square root of the variance, and takes the same\n"
     "population=awake option and gives the same errors. The answer is a\n"
     "float.\n"
     "\n"
     "nya> adopt statistics\n"
     "nya> statistics.stdev([2, 4, 4, 4, 5, 5, 7, 9], population=awake)\n"
     "2.0"},

    {"json", NULL,
     "The json module: turn Nyathon values into JSON text and back.\n"
     "\n"
     "JSON is a plain text format for data that many programs understand.\n"
     "Bring the module in with adopt json. Dicts become objects, lists and\n"
     "tuples become arrays, and awake, asleep and void become true, false and\n"
     "null. Text that is not valid JSON is a JSONError, a kind of ValueError.\n"
     "\n"
     "In a Nyathon string { and } start a template, so write JSON text in a\n"
     "raw string like r'{\"a\": 1}'.\n"
     "\n"
     "nya> adopt json\n"
     "nya> json.parse('[1, 2.5, \"hi\", true, null]')\n"
     "[1, 2.5, \"hi\", awake, void]\n"
     "nya> purr(json.stringify({\"name\": \"Mochi\", \"lives\": 9}))\n"
     "{\"name\": \"Mochi\", \"lives\": 9}"},

    {"json.parse", "json.parse(text)",
     "Reads JSON text and gives the Nyathon value it describes.\n"
     "\n"
     "Objects become dicts, arrays become lists, numbers with a fraction\n"
     "become floats, and true, false and null become awake, asleep and void.\n"
     "Bad text is a JSONError that says where it went wrong, such as:\n"
     "Unexpected end of JSON text (line 1, column 4). Text that is not a str\n"
     "is a TypeError.\n"
     "\n"
     "nya> adopt json\n"
     "nya> json.parse(r'{\"name\": \"Mochi\", \"age\": 3}')\n"
     "{\"name\": \"Mochi\", \"age\": 3}\n"
     "nya> json.parse(\"[1, 2.5]\")\n"
     "[1, 2.5]"},

    {"json.stringify", "json.stringify(value, indent=void, sort_keys=asleep)",
     "Turns a Nyathon value into JSON text.\n"
     "\n"
     "Dicts (with str keys), lists, tuples, strs, numbers, awake, asleep and\n"
     "void work; anything else is a JSONError such as: Can't turn a set into\n"
     "JSON. With indent=2 the text is spread over lines with 2 spaces per\n"
     "level (indent is a whole number from 0 to 1000). With sort_keys=awake\n"
     "the dict keys come out in order.\n"
     "\n"
     "nya> adopt json\n"
     "nya> purr(json.stringify([1, \"two\", 3.0]))\n"
     "[1, \"two\", 3.0]\n"
     "nya> purr(json.stringify({\"b\": 1, \"a\": 2}, sort_keys=awake))\n"
     "{\"a\": 2, \"b\": 1}\n"
     "nya> purr(json.stringify({\"a\": [1, 2]}, indent=2))\n"
     "{\n"
     "  \"a\": [\n"
     "    1,\n"
     "    2\n"
     "  ]\n"
     "}"},

    {"json.read", "json.read(path)",
     "Reads the file at path and gives the value of the JSON inside it.\n"
     "\n"
     "It is read_text followed by parse. A missing file is a FileError:\n"
     "Can't read 'zz.json' (not found), and bad JSON is a JSONError. The\n"
     "example changes a real file, so it is not run by help.\n"
     "\n"
     "    json.read(\"cats.json\")    # {\"names\": [\"Mochi\", \"Cookie\"]}"},

    {"json.write", "json.write(path, value, indent=2)",
     "Writes value as JSON text into the file at path, ending with a newline.\n"
     "\n"
     "It replaces the file if it exists. indent works as in stringify (the\n"
     "default 2 spreads the text over lines; indent=void keeps it on one\n"
     "line). The file is not touched if the value can't be turned into JSON.\n"
     "The example changes a real file, so it is not run by help.\n"
     "\n"
     "    json.write(\"cats.json\", {\"names\": [\"Mochi\", \"Cookie\"]})"},

    {"json.JSONError", "clan JSONError(ValueError)",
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

    {"regex", NULL,
     "The regex module: find, check, replace and split text with patterns.\n"
     "\n"
     "A pattern is a short text that describes what to look for. Bring the\n"
     "module in with adopt regex. In a pattern, a plain letter matches\n"
     "itself, . matches any one character, \\d is a digit, \\w a letter,\n"
     "digit or _, \\s a space or tab, \\b a word edge, [abc] one of a, b or c,\n"
     "[^abc] anything else, * + ? {2,3} repeat the thing before them, | means\n"
     "or, ( ) make a group you can read back, and ^ and $ mean the start and\n"
     "end. Classes like \\d and \\w only know ASCII letters. Look-ahead,\n"
     "look-behind and backreferences are not supported.\n"
     "\n"
     "Write patterns as raw strings like r\"\\d+\", where a backslash is just a\n"
     "backslash (in an ordinary string \"\\d\" is a SyntaxError). A bad pattern\n"
     "is a RegexError, a kind of ValueError.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"\\d+\", \"abc123def\")\n"
     "<Match \"123\" at 3..6>\n"
     "nya> regex.find_all(r\"\\d+\", \"a1 b22 c333\")\n"
     "[\"1\", \"22\", \"333\"]\n"
     "nya> regex.replace(r\"\\d+\", \"a1 b22\", \"#\")\n"
     "\"a# b#\""},

    {"regex.compile", "regex.compile(pattern, flags=0)",
     "Prepares a pattern once and gives a Regex you can use again and again.\n"
     "\n"
     "pattern is a str, and flags is a number made from IGNORE_CASE,\n"
     "MULTILINE and DOTALL (add them with |). A bad pattern is a\n"
     "RegexError: Missing ')' to close the group (position 0).\n"
     "\n"
     "nya> adopt regex\n"
     "nya> cat r = regex.compile(r\"\\d+\")\n"
     "nya> r\n"
     "<Regex \"\\d+\">\n"
     "nya> r.find_all(\"a1 b22\")\n"
     "[\"1\", \"22\"]"},

    {"regex.match", "regex.match(pattern, text, flags=0)",
     "Checks whether text starts with the pattern, and gives a Match or void.\n"
     "\n"
     "Only the very start of text counts: use search to look anywhere in it.\n"
     "pattern can be a str or a compiled Regex. Giving flags together with a\n"
     "Regex is a ValueError: regex.match() can't take flags with a compiled\n"
     "Regex.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.match(r\"\\d+\", \"123abc\")\n"
     "<Match \"123\" at 0..3>\n"
     "nya> purr(regex.match(r\"\\d+\", \"abc123\"))\n"
     "void"},

    {"regex.full_match", "regex.full_match(pattern, text, flags=0)",
     "Checks whether the whole text fits the pattern, and gives a Match or\n"
     "void.\n"
     "\n"
     "Anything left over after the pattern makes it void.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> purr(regex.full_match(r\"\\d+\", \"123abc\"))\n"
     "void\n"
     "nya> regex.full_match(r\"\\d+\", \"123\")\n"
     "<Match \"123\" at 0..3>"},

    {"regex.search", "regex.search(pattern, text, flags=0)",
     "Looks for the pattern anywhere in text and gives the first Match, or\n"
     "void.\n"
     "\n"
     "pattern can be a str or a compiled Regex. A pattern of another type is\n"
     "a TypeError: regex.search() argument 'pattern' must be a str or a\n"
     "Regex, got int.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"\\d+\", \"abc123def\")\n"
     "<Match \"123\" at 3..6>\n"
     "nya> purr(regex.search(r\"\\d+\", \"abc\"))\n"
     "void"},

    {"regex.find_all", "regex.find_all(pattern, text, flags=0)",
     "Gives a list of every piece of text that fits the pattern.\n"
     "\n"
     "The list holds the whole matched texts, even when the pattern has\n"
     "groups. Nothing found gives [].\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.find_all(r\"\\d+\", \"a1 b22 c333\")\n"
     "[\"1\", \"22\", \"333\"]\n"
     "nya> regex.find_all(\"x\", \"abc\")\n"
     "[]"},

    {"regex.replace", "regex.replace(pattern, text, repl, count=-1, flags=0)",
     "Gives a copy of text with each match of the pattern replaced by repl.\n"
     "\n"
     "repl is a str, where $1, $2 and so on stand for the groups, ${name}\n"
     "for a named group and $$ for a dollar sign, or a function that gets\n"
     "each Match and brings back the new text. count says how many to\n"
     "replace (-1 means all). A group that doesn't exist is an IndexError:\n"
     "No group 7; this pattern has 1.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.replace(r\"(\\w+)@(\\w+)\", \"me@home\", \"$2 at $1\")\n"
     "\"home at me\"\n"
     "nya> regex.replace(r\"\\d\", \"a1b2c3\", \"#\", count=2)\n"
     "\"a#b#c3\"\n"
     "nya> regex.replace(r\"\\d+\", \"a1 b22\", kitten(m): str(int(m.text) * 2))\n"
     "\"a2 b44\""},

    {"regex.split", "regex.split(pattern, text, max=-1, flags=0)",
     "Cuts text at every match of the pattern and gives the list of pieces.\n"
     "\n"
     "max says how many cuts to make at most (-1 means as many as there\n"
     "are). Text caught by groups is not added to the list.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.split(r\",\\s*\", \"a, b,c\")\n"
     "[\"a\", \"b\", \"c\"]\n"
     "nya> regex.split(\",\", \"a,b,c\", max=1)\n"
     "[\"a\", \"b,c\"]"},

    {"regex.escape", "regex.escape(text)",
     "Puts a backslash before every special character in text, so a pattern\n"
     "made from it matches the text exactly.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> purr(regex.escape(\"a.b*c\"))\n"
     "a\\.b\\*c"},

    {"regex.IGNORE_CASE", "regex.IGNORE_CASE",
     "A flag that makes a pattern ignore capital letters. Its value is 1.\n"
     "\n"
     "Only the letters a to z are affected. Join flags with |.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(\"abc\", \"ABC\", regex.IGNORE_CASE)\n"
     "<Match \"ABC\" at 0..3>"},

    {"regex.MULTILINE", "regex.MULTILINE",
     "A flag that lets ^ and $ match at the start and end of every line, not\n"
     "just of the whole text. Its value is 2.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(\"^b\", \"a\\nb\", regex.MULTILINE)\n"
     "<Match \"b\" at 2..3>\n"
     "nya> purr(regex.search(\"^b\", \"a\\nb\"))\n"
     "void"},

    {"regex.DOTALL", "regex.DOTALL",
     "A flag that makes the dot in a pattern match a newline too. Its value\n"
     "is 4.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> purr(regex.search(\"a.b\", \"a\\nb\"))\n"
     "void\n"
     "nya> regex.search(\"a.b\", \"a\\nb\", regex.DOTALL)\n"
     "<Match \"a\\nb\" at 0..3>"},

    {"regex.RegexError", "clan RegexError(ValueError)",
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

    {"regex.Regex", NULL,
     "A compiled pattern, made by regex.compile().\n"
     "\n"
     "You can't make one directly: that is a TypeError: Can't create a Regex\n"
     "directly; use regex.compile(). Its attributes are pattern (the text of\n"
     "the pattern) and flags (the flags number), and its methods are match,\n"
     "full_match, search, find_all, replace and split. They work like the\n"
     "regex functions of the same names, without the pattern argument.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> cat r = regex.compile(\"a\", regex.IGNORE_CASE)\n"
     "nya> r.pattern\n"
     "\"a\"\n"
     "nya> r.flags\n"
     "1"},

    {"regex.Regex.pattern", "regex.Regex.pattern",
     "The text the pattern was made from.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a+\").pattern\n"
     "\"a+\""},

    {"regex.Regex.flags", "regex.Regex.flags",
     "The flags number the pattern was compiled with, 0 for none.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\", regex.MULTILINE).flags\n"
     "2"},

    {"regex.Regex.match", "regex.Regex.match(text)",
     "Checks whether text starts with the pattern, and gives a Match or void.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\").match(\"abc\")\n"
     "<Match \"a\" at 0..1>\n"
     "nya> purr(regex.compile(\"a\").match(\"bca\"))\n"
     "void"},

    {"regex.Regex.full_match", "regex.Regex.full_match(text)",
     "Checks whether the whole text fits the pattern, and gives a Match or\n"
     "void.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> purr(regex.compile(\"a\").full_match(\"abc\"))\n"
     "void\n"
     "nya> regex.compile(\"a+\").full_match(\"aaa\")\n"
     "<Match \"aaa\" at 0..3>"},

    {"regex.Regex.search", "regex.Regex.search(text)",
     "Looks for the pattern anywhere in text and gives the first Match, or\n"
     "void.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\").search(\"bca\")\n"
     "<Match \"a\" at 2..3>"},

    {"regex.Regex.find_all", "regex.Regex.find_all(text)",
     "Gives a list of every piece of text that fits the pattern.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\").find_all(\"banana\")\n"
     "[\"a\", \"a\", \"a\"]"},

    {"regex.Regex.replace", "regex.Regex.replace(text, repl, count=-1)",
     "Gives a copy of text with each match replaced by repl.\n"
     "\n"
     "repl and count work as in regex.replace: a str with $1 style groups or\n"
     "a function, and count -1 for all.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\").replace(\"banana\", \"o\", 2)\n"
     "\"bonona\""},

    {"regex.Regex.split", "regex.Regex.split(text, max=-1)",
     "Cuts text at every match of the pattern and gives the list of pieces.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.compile(\"a\").split(\"banana\", 1)\n"
     "[\"b\", \"nana\"]"},

    {"regex.Match", NULL,
     "One match found by a regex search: the text that fitted and where it\n"
     "was.\n"
     "\n"
     "You get one from match, full_match or search, and a function given to\n"
     "replace gets one for each match. It can't be made directly. Its\n"
     "attributes are text, start and end; its methods are group, groups and\n"
     "named.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> cat m = regex.search(r\"(\\d+)-(\\d+)\", \"tel 555-1234\")\n"
     "nya> m\n"
     "<Match \"555-1234\" at 4..12>\n"
     "nya> m.text\n"
     "\"555-1234\"\n"
     "nya> m.group(1)\n"
     "\"555\""},

    {"regex.Match.text", "regex.Match.text",
     "The whole piece of text that matched.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"\\d+\", \"abc123def\").text\n"
     "\"123\""},

    {"regex.Match.start", "regex.Match.start",
     "The position where the match begins, counting characters from 0.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"\\d+\", \"abc123def\").start\n"
     "3"},

    {"regex.Match.end", "regex.Match.end",
     "The position just after the match, counting characters from 0.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"\\d+\", \"abc123def\").end\n"
     "6"},

    {"regex.Match.group", "regex.Match.group(n=0)",
     "Gives the text caught by group n, or void if that group took no part.\n"
     "\n"
     "n is a number (0 is the whole match, 1 the first ( ) group and so on)\n"
     "or the name of a group made like (?P<name>...). An unknown group is\n"
     "an IndexError: No group 5; this pattern has 2. (or No group named\n"
     "'zz'.).\n"
     "\n"
     "nya> adopt regex\n"
     "nya> cat m = regex.search(r\"(\\d+)-(\\d+)\", \"tel 555-1234\")\n"
     "nya> m.group()\n"
     "\"555-1234\"\n"
     "nya> m.group(2)\n"
     "\"1234\""},

    {"regex.Match.groups", "regex.Match.groups()",
     "Gives a tuple of the text of every ( ) group, from the first one on.\n"
     "\n"
     "A group that took no part gives void in its place.\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"(\\d+)-(\\d+)\", \"tel 555-1234\").groups()\n"
     "(\"555\", \"1234\")\n"
     "nya> regex.search(\"(a)|(b)\", \"b\").groups()\n"
     "(void, \"b\")"},

    {"regex.Match.named", "regex.Match.named()",
     "Gives a dict of group name to text, for the groups that have a name.\n"
     "\n"
     "Name a group with (?P<name>...).\n"
     "\n"
     "nya> adopt regex\n"
     "nya> regex.search(r\"(?P<year>\\d+)-(?P<month>\\d+)\", \"2026-12\").named()\n"
     "{\"year\": \"2026\", \"month\": \"12\"}"},

    {"testing", NULL,
     "The testing module: write small checks (tests) for your code and run\n"
     "them.\n"
     "\n"
     "A test is a function that does nothing when everything is fine and\n"
     "fails when something is wrong. Bring the module in with adopt testing,\n"
     "register each test with testing.test, check things with the expect\n"
     "tools, and finish with testing.run(). A failing expect raises an\n"
     "InsistError that carries the message. You can also run a whole file or\n"
     "folder of tests (files named test_*.nya) with: nyathon --test PATH.\n"
     "\n"
     "The testing module prints straight to the screen, so these examples\n"
     "are shown indented and help does not run them.\n"
     "\n"
     "    adopt testing\n"
     "\n"
     "    think adds():\n"
     "        testing.expect_equal(1 + 1, 2)\n"
     "\n"
     "    testing.test(\"adds\", adds)\n"
     "    testing.run()\n"
     "\n"
     "That prints:\n"
     "\n"
     "    PASS adds\n"
     "    1 test: 1 passed, 0 failed"},

    {"testing.test", "testing.test(name_or_fn, fn=void)",
     "Registers a test to be run later by testing.run().\n"
     "\n"
     "Give a name and a function: testing.test(\"adds\", adds). Or give just\n"
     "a function, testing.test(adds), and its own name is used. That second\n"
     "form also works as a decorator, a line above the function:\n"
     "@testing.test. A name with no function is a TypeError: testing.test()\n"
     "needs a function to go with the name.\n"
     "\n"
     "    @testing.test\n"
     "    think cat_purrs():\n"
     "        testing.expect(awake)"},

    {"testing.expect", "testing.expect(cond, msg=void)",
     "Checks that cond is true, and fails the test if it is not.\n"
     "\n"
     "When it fails, the error says expect failed, followed by msg if you\n"
     "gave one.\n"
     "\n"
     "    testing.expect(2 > 3, \"two is not bigger\")\n"
     "\n"
     "fails with:\n"
     "\n"
     "    expect failed: two is not bigger"},

    {"testing.expect_equal", "testing.expect_equal(got, want)",
     "Checks that got and want are equal, and fails the test if they are\n"
     "not.\n"
     "\n"
     "The message shows both values, got first.\n"
     "\n"
     "    testing.expect_equal(1 + 1, 3)\n"
     "\n"
     "fails with:\n"
     "\n"
     "    expect_equal failed: got 2, want 3."},

    {"testing.expect_not_equal", "testing.expect_not_equal(got, other)",
     "Checks that got and other are different, and fails the test if they\n"
     "are equal.\n"
     "\n"
     "    testing.expect_not_equal(5, 5)\n"
     "\n"
     "fails with:\n"
     "\n"
     "    expect_not_equal failed: both are 5."},

    {"testing.expect_close", "testing.expect_close(got, want, tol=1e-9)",
     "Checks that two numbers are almost equal: at most tol apart.\n"
     "\n"
     "Use it for decimals, where 0.1 + 0.2 is not exactly 0.3. tol is how\n"
     "far apart they may be (a tiny amount unless you say otherwise) and\n"
     "must not be negative, or you get a ValueError: expect_close() tol must\n"
     "be 0 or more, got -1.\n"
     "\n"
     "    testing.expect_close(0.1 + 0.2, 0.3)             # passes\n"
     "    testing.expect_close(0.1 + 0.2, 0.31, 0.001)     # fails\n"
     "\n"
     "The second one fails with this message (on one line):\n"
     "\n"
     "    expect_close failed: 0.30000000000000004 and 0.31 differ by\n"
     "    0.009999999999999953 (more than 0.001)."},

    {"testing.expect_hiss", "testing.expect_hiss(error_type, fn)",
     "Checks that calling fn raises an error of the kind error_type.\n"
     "\n"
     "fn is called with no arguments. A matching error is what you want,\n"
     "so the test carries on. If fn raises nothing, the test fails with:\n"
     "expect_hiss failed: ValueError was not raised. If error_type is not an\n"
     "error type you get a TypeError: testing.expect_hiss() needs an error\n"
     "type, like ValueError, got int.\n"
     "\n"
     "    testing.expect_hiss(ValueError, kitten(): int(\"x\"))"},

    {"testing.run", "testing.run()",
     "Runs every registered test that has not run yet and prints the result\n"
     "of each, then a summary.\n"
     "\n"
     "Each test prints PASS name, or FAIL name with the message and the\n"
     "place of the error. The summary looks like: 7 tests: 2 passed,\n"
     "5 failed. Tests run in the order they were registered. It gives back\n"
     "awake when no test failed, and asleep otherwise.\n"
     "\n"
     "    PASS adds\n"
     "    FAIL wrong\n"
     "        expect_equal failed: got 2, want 3.\n"
     "        tests.nya:7\n"
     "    2 tests: 1 passed, 1 failed"},

    {"gui", NULL,
     "The gui module: windows you can draw in, with buttons, labels, text\n"
     "boxes, the keyboard and the mouse.\n"
     "\n"
     "Bring it in with adopt gui, open a window with gui.window(), draw on it\n"
     "with its methods, and keep it alive with gui.run(). A spot in the window\n"
     "is (x, y): x counts pixels from the left edge and y counts down from\n"
     "the top, so (0, 0) is the top-left corner.\n"
     "\n"
     "A colour is a name such as \"red\" (black white red green lime blue yellow\n"
     "orange purple pink brown gray grey silver cyan magenta navy teal maroon\n"
     "olive), a hex text like \"#ff9900\" or \"#f90\", or a tuple (r, g, b) of\n"
     "three whole numbers from 0 to 255. An unknown name is a ValueError:\n"
     "Unknown color 'rde'. Did you mean 'red'?\n"
     "\n"
     "The examples in help only use hidden=awake windows: they are drawn in\n"
     "memory and never appear on the screen, which is also handy for tests.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.rect(10, 10, 20, 20, \"red\")\n"
     "nya> w.pixel(15, 15)\n"
     "(255, 0, 0)"},

    {"gui.window", "gui.window(title, width, height, hidden=asleep)",
     "Opens a window with the given title and size in pixels, and gives it\n"
     "back.\n"
     "\n"
     "The width and height are from 1 to 8192, or you get a ValueError:\n"
     "gui.window() size must be from 1 to 8192, got 0x10. A window starts\n"
     "black. With hidden=awake the window is never shown on the screen. The\n"
     "example uses hidden=awake; leave it out to see the window.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> w\n"
     "<Window \"demo\" 200x100 hidden>\n"
     "nya> w.width\n"
     "200"},

    {"gui.run", "gui.run(w, frame, fps=60)",
     "Keeps the window w alive and calls frame(dt) again and again, fps\n"
     "times a second, until the window is closed.\n"
     "\n"
     "dt is the time since the last frame in seconds. After each frame the\n"
     "window handles input and shows what you drew. fps is from 1 to 1000,\n"
     "or you get a ValueError: gui.run() fps must be from 1 to 1000, got 0.\n"
     "The loop ends when the window is closed (by the person, or by your\n"
     "frame calling w.close()). For a hidden window nothing waits and dt is\n"
     "exactly 1 divided by fps.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat frames = []\n"
     "nya> think frame(dt):\n"
     "...     frames.append(dt)\n"
     "...     if len(frames) == 3:\n"
     "...         w.close()\n"
     "...\n"
     "nya> gui.run(w, frame, fps=10)\n"
     "nya> frames\n"
     "[0.1, 0.1, 0.1]"},

    {"gui.Window", NULL,
     "A window made by gui.window(): a picture you can draw on.\n"
     "\n"
     "You can't make one any other way. Its attributes are is_open, width and\n"
     "height. Its drawing methods are clear, rect, circle, line and text;\n"
     "show puts the picture on the screen; pixel reads one dot back. Input\n"
     "comes from events, key_down and mouse (and simulate makes pretend\n"
     "input), and widgets are made with button, label and textbox. close\n"
     "closes the window. After it is closed, drawing raises a ValueError:\n"
     "The window is closed.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.is_open\n"
     "awake\n"
     "nya> w.close()\n"
     "nya> w.is_open\n"
     "asleep\n"
     "nya> w\n"
     "<Window \"demo\" 100x50 hidden closed>"},

    {"gui.Window.is_open", "gui.Window.is_open",
     "Tells whether the window is still open: awake or asleep.\n"
     "\n"
     "It turns asleep when you call close() or the person closes the window.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.is_open\n"
     "awake"},

    {"gui.Window.width", "gui.Window.width",
     "The width of the window in pixels.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> gui.window(\"demo\", 100, 50, hidden=awake).width\n"
     "100"},

    {"gui.Window.height", "gui.Window.height",
     "The height of the window in pixels.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> gui.window(\"demo\", 100, 50, hidden=awake).height\n"
     "50"},

    {"gui.Window.clear", "gui.Window.clear(color)",
     "Paints the whole window with one colour.\n"
     "\n"
     "An unknown colour is a ValueError such as: Unknown color 'nope'.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.clear(\"navy\")\n"
     "nya> w.pixel(0, 0)\n"
     "(0, 0, 128)"},

    {"gui.Window.rect", "gui.Window.rect(x, y, width, height, color, fill=awake)",
     "Draws a rectangle with its top-left corner at (x, y).\n"
     "\n"
     "With fill=asleep only the outline is drawn.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.rect(10, 10, 30, 20, \"red\")\n"
     "nya> w.pixel(20, 20)\n"
     "(255, 0, 0)\n"
     "nya> w.rect(50, 10, 30, 20, \"lime\", fill=asleep)\n"
     "nya> w.pixel(60, 20)\n"
     "(0, 0, 0)"},

    {"gui.Window.circle", "gui.Window.circle(x, y, r, color, fill=awake)",
     "Draws a circle with its centre at (x, y) and radius r.\n"
     "\n"
     "A negative radius is a ValueError: w.circle() radius must be >= 0,\n"
     "got -1. With fill=asleep only the outline is drawn.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.circle(50, 25, 10, \"yellow\")\n"
     "nya> w.pixel(50, 25)\n"
     "(255, 255, 0)"},

    {"gui.Window.line", "gui.Window.line(x1, y1, x2, y2, color, thick=1)",
     "Draws a straight line from (x1, y1) to (x2, y2).\n"
     "\n"
     "thick is the width in pixels, from 1 to 100, or you get a ValueError:\n"
     "w.line() thick must be from 1 to 100, got 0.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.line(0, 0, 99, 0, \"white\")\n"
     "nya> w.pixel(50, 0)\n"
     "(255, 255, 255)"},

    {"gui.Window.text", "gui.Window.text(x, y, text, color, size=16)",
     "Writes the str text with its top-left corner at (x, y).\n"
     "\n"
     "size is the height of a letter in pixels, from 8 to 256, or you get a\n"
     "ValueError: w.text() size must be from 8 to 256, got 4. The letters\n"
     "are drawn in a plain blocky font.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.text(5, 5, \"Hi\", \"white\", size=16)"},

    {"gui.Window.show", "gui.Window.show()",
     "Handles waiting input, draws the buttons, labels and text boxes on top\n"
     "of your picture, and shows the result.\n"
     "\n"
     "Call it once per frame when you run your own loop (gui.run does it for\n"
     "you). Button callbacks run here. A hidden window handles the input but\n"
     "shows nothing. On a closed window it is a ValueError: The window is\n"
     "closed.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.show()"},

    {"gui.Window.close", "gui.Window.close()",
     "Closes the window.\n"
     "\n"
     "Closing an already closed window does nothing. Afterwards drawing is a\n"
     "ValueError: The window is closed., but is_open, width and height can\n"
     "still be read.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.close()\n"
     "nya> investigate:\n"
     "...     w.clear(\"red\")\n"
     "... catch ValueError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "The window is closed."},

    {"gui.Window.pixel", "gui.Window.pixel(x, y)",
     "Reads the colour of one dot of the picture as a tuple (r, g, b).\n"
     "\n"
     "A spot outside the window is an IndexError: Pixel (200, 0) is outside\n"
     "the 200x100 window. Buttons, labels and text boxes only appear in the\n"
     "picture after show().\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.clear(\"orange\")\n"
     "nya> w.pixel(3, 3)\n"
     "(255, 165, 0)"},

    {"gui.Window.simulate", "gui.Window.simulate(kind, key=void, x=void, y=void, button=void, text=void)",
     "Pretends the person did something, so you can test without a real\n"
     "person.\n"
     "\n"
     "kind is one of \"key\", \"key_up\", \"mouse_down\", \"mouse_up\", \"mouse_move\",\n"
     "\"close\" or \"text\". A key event needs key=, a mouse_down or mouse_up\n"
     "needs x=, y= and button= (\"left\", \"right\" or \"middle\"), a mouse_move\n"
     "needs x= and y=, and a text event needs text=. An argument the kind\n"
     "doesn't use is refused: w.simulate() doesn't take x=... for a \"key\"\n"
     "event. The pretend input is handled the next time the window handles\n"
     "input (show, events or gui.run).\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"key\", key=\"space\")\n"
     "nya> w.key_down(\"space\")\n"
     "asleep\n"
     "nya> w.show()\n"
     "nya> w.key_down(\"space\")\n"
     "awake"},

    {"gui.Window.key_down", "gui.Window.key_down(name)",
     "Tells whether the key called name is held down: awake or asleep.\n"
     "\n"
     "The answer is as of the last time the window handled input (show,\n"
     "events or gui.run). Key names are a to z, 0 to 9, left, right, up,\n"
     "down, space, enter, escape, backspace, tab, shift, ctrl, alt, delete,\n"
     "home, end, page_up, page_down and f1 to f12. Any other name is a\n"
     "ValueError such as: Unknown key name 'LEFT'. Did you mean 'left'?\n"
     "\n"
     "On Linux (X11) a key is named after the first keyboard layout. If\n"
     "that layout has no Latin letters (Russian first and English second,\n"
     "say), the letter keys are named \"unknown\"; put a Latin layout first\n"
     "for games that use letter keys. Typed text in a text box is not\n"
     "affected.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.key_down(\"left\")\n"
     "asleep"},

    {"gui.Window.mouse", "gui.Window.mouse()",
     "Gives the last known mouse position as a tuple (x, y).\n"
     "\n"
     "It is updated each time the window handles input, and is (0, 0) before\n"
     "any mouse input arrives.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"mouse_move\", x=7, y=8)\n"
     "nya> w.show()\n"
     "nya> w.mouse()\n"
     "(7, 8)"},

    {"gui.Window.events", "gui.Window.events()",
     "Gives a generator of the Events waiting for you, oldest first.\n"
     "\n"
     "Use it as for e in w.events(): in your frame function. It first lets\n"
     "the window handle input, and it stops when no events are left, so each\n"
     "event is seen once. Up to 1024 events are kept; the oldest are dropped\n"
     "if you don't read them. Events that arrived before the window closed\n"
     "can still be read, ending with a \"close\" event.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"mouse_down\", x=5, y=6, button=\"left\")\n"
     "nya> for e in w.events():\n"
     "...     purr(e)\n"
     "...\n"
     "Event(kind=\"mouse_down\", key=void, x=5, y=6, button=\"left\")"},

    {"gui.Window.button", "gui.Window.button(x, y, text, on_click)",
     "Adds a clickable button with its top-left corner at (x, y).\n"
     "\n"
     "on_click is a function with no parameters, called when the left mouse\n"
     "button is pressed and let go on the button. Buttons are drawn when you\n"
     "call show(). The button is as wide as its text plus a little room, and\n"
     "32 pixels tall. A value that is not a function is a TypeError:\n"
     "w.button() argument 'on_click' must be a function, got int.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat clicks = [0]\n"
     "nya> think hit():\n"
     "...     clicks[0] += 1\n"
     "...\n"
     "nya> cat b = w.button(10, 10, \"OK\", hit)\n"
     "nya> w.simulate(\"mouse_down\", x=15, y=15, button=\"left\")\n"
     "nya> w.simulate(\"mouse_up\", x=15, y=15, button=\"left\")\n"
     "nya> w.show()\n"
     "nya> clicks\n"
     "[1]"},

    {"gui.Window.label", "gui.Window.label(x, y, text, color=\"white\")",
     "Adds a line of text that stays in the window, with its top-left corner\n"
     "at (x, y).\n"
     "\n"
     "Unlike w.text, a label stays when you clear the window and you can\n"
     "change it later through its text attribute. Labels are drawn when you\n"
     "call show().\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat score = w.label(5, 5, \"Score: 0\")\n"
     "nya> score.text = \"Score: 1\"\n"
     "nya> score\n"
     "<Label \"Score: 1\">"},

    {"gui.Window.textbox", "gui.Window.textbox(x, y, width)",
     "Adds a box the person can type into, with its top-left corner at\n"
     "(x, y).\n"
     "\n"
     "width is in pixels, from 32 to 8192, or you get a ValueError:\n"
     "w.textbox() width must be from 32 to 8192, got 10. Click the box to\n"
     "type in it, and read what was typed from its text attribute.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> cat t = w.textbox(10, 10, 100)\n"
     "nya> w.simulate(\"mouse_down\", x=20, y=20, button=\"left\")\n"
     "nya> w.simulate(\"text\", text=\"hi\")\n"
     "nya> w.show()\n"
     "nya> t.text\n"
     "\"hi\""},

    {"gui.Button", NULL,
     "A clickable button made by w.button().\n"
     "\n"
     "It has the attributes x, y and text, which you can read and change, and\n"
     "the method remove(). You can't make one any other way.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat b = w.button(10, 10, \"OK\", kitten(): 1)\n"
     "nya> b\n"
     "<Button \"OK\">"},

    {"gui.Button.x", "gui.Button.x",
     "How far the button is from the left edge, in pixels. You can change it.\n"
     "\n"
     "A value that is not a number is a TypeError: Button.x must be a number,\n"
     "got str.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat b = w.button(10, 10, \"OK\", kitten(): 1)\n"
     "nya> b.x = 20\n"
     "nya> b.x\n"
     "20"},

    {"gui.Button.y", "gui.Button.y",
     "How far the button is from the top edge, in pixels. You can change it.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat b = w.button(10, 10, \"OK\", kitten(): 1)\n"
     "nya> b.y\n"
     "10"},

    {"gui.Button.text", "gui.Button.text",
     "The words on the button. You can change them.\n"
     "\n"
     "A value that is not a str is a TypeError: Button.text must be a\n"
     "string, got int.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat b = w.button(10, 10, \"OK\", kitten(): 1)\n"
     "nya> b.text = \"Go\"\n"
     "nya> b\n"
     "<Button \"Go\">"},

    {"gui.Button.remove", "gui.Button.remove()",
     "Takes the button off the window for good.\n"
     "\n"
     "It stops drawing and stops reacting at once. Reading its x, y or text\n"
     "afterwards is a ValueError: This widget was removed. Removing twice is\n"
     "fine.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat b = w.button(10, 10, \"OK\", kitten(): 1)\n"
     "nya> b.remove()\n"
     "nya> b\n"
     "<Button \"OK\" removed>"},

    {"gui.Label", NULL,
     "A line of text made by w.label().\n"
     "\n"
     "It has the attributes x, y and text, which you can read and change, and\n"
     "the method remove(). You can't make one any other way.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.label(5, 5, \"Hello\")\n"
     "<Label \"Hello\">"},

    {"gui.Label.x", "gui.Label.x",
     "How far the label is from the left edge, in pixels. You can change it.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat l = w.label(5, 8, \"Hello\")\n"
     "nya> l.x\n"
     "5"},

    {"gui.Label.y", "gui.Label.y",
     "How far the label is from the top edge, in pixels. You can change it.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat l = w.label(5, 8, \"Hello\")\n"
     "nya> l.y\n"
     "8"},

    {"gui.Label.text", "gui.Label.text",
     "The words of the label. You can change them.\n"
     "\n"
     "A value that is not a str is a TypeError: Label.text must be a string,\n"
     "got int.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat l = w.label(5, 8, \"Hello\")\n"
     "nya> l.text = \"Bye\"\n"
     "nya> l.text\n"
     "\"Bye\""},

    {"gui.Label.remove", "gui.Label.remove()",
     "Takes the label off the window for good.\n"
     "\n"
     "Reading its x, y or text afterwards is a ValueError: This widget was\n"
     "removed. Removing twice is fine.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> cat l = w.label(5, 8, \"Hello\")\n"
     "nya> l.remove()\n"
     "nya> l\n"
     "<Label \"Hello\" removed>"},

    {"gui.TextBox", NULL,
     "A box the person can type into, made by w.textbox().\n"
     "\n"
     "It has the attributes x, y and text (what has been typed so far), which\n"
     "you can read and change, and the method remove(). Click it to start\n"
     "typing; Backspace deletes the last letter. You can't make one any other\n"
     "way.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> w.textbox(10, 10, 100)\n"
     "<TextBox \"\">"},

    {"gui.TextBox.x", "gui.TextBox.x",
     "How far the box is from the left edge, in pixels. You can change it.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> cat t = w.textbox(10, 20, 100)\n"
     "nya> t.x\n"
     "10"},

    {"gui.TextBox.y", "gui.TextBox.y",
     "How far the box is from the top edge, in pixels. You can change it.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> cat t = w.textbox(10, 20, 100)\n"
     "nya> t.y\n"
     "20"},

    {"gui.TextBox.text", "gui.TextBox.text",
     "The text in the box. It starts as \"\" and you can change it.\n"
     "\n"
     "A value that is not a str is a TypeError: TextBox.text must be a\n"
     "string, got int.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> cat t = w.textbox(10, 20, 100)\n"
     "nya> t.text = \"meow\"\n"
     "nya> t\n"
     "<TextBox \"meow\">"},

    {"gui.TextBox.remove", "gui.TextBox.remove()",
     "Takes the text box off the window for good.\n"
     "\n"
     "Reading its x, y or text afterwards is a ValueError: This widget was\n"
     "removed. Removing twice is fine.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 200, 100, hidden=awake)\n"
     "nya> cat t = w.textbox(10, 20, 100)\n"
     "nya> t.remove()\n"
     "nya> t\n"
     "<TextBox \"\" removed>"},

    {"gui.Event", NULL,
     "One thing the person did, such as pressing a key or clicking, as given\n"
     "by w.events().\n"
     "\n"
     "An Event is a small read-only record with the fields kind, key, x, y\n"
     "and button. A field that doesn't apply is void.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"key\", key=\"a\")\n"
     "nya> for e in w.events():\n"
     "...     purr(e)\n"
     "...\n"
     "Event(kind=\"key\", key=\"a\", x=void, y=void, button=void)"},

    {"gui.Event.kind", "gui.Event.kind",
     "What happened, as a str: \"key\" or \"key_up\" (a key went down or up),\n"
     "\"mouse_down\", \"mouse_up\" or \"mouse_move\", or \"close\" (the window was\n"
     "closed).\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"close\")\n"
     "nya> for e in w.events():\n"
     "...     purr(e.kind)\n"
     "...\n"
     "close"},

    {"gui.Event.key", "gui.Event.key",
     "The name of the key for a \"key\" or \"key_up\" event, such as \"a\" or\n"
     "\"space\". For other events it is void.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"key\", key=\"space\")\n"
     "nya> for e in w.events():\n"
     "...     purr(e.key)\n"
     "...\n"
     "space"},

    {"gui.Event.x", "gui.Event.x",
     "How far the mouse was from the left edge, for a mouse event. For other\n"
     "events it is void.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"mouse_move\", x=7, y=8)\n"
     "nya> for e in w.events():\n"
     "...     purr(e.x)\n"
     "...\n"
     "7"},

    {"gui.Event.y", "gui.Event.y",
     "How far the mouse was from the top edge, for a mouse event. For other\n"
     "events it is void.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"mouse_move\", x=7, y=8)\n"
     "nya> for e in w.events():\n"
     "...     purr(e.y)\n"
     "...\n"
     "8"},

    {"gui.Event.button", "gui.Event.button",
     "Which mouse button, \"left\", \"right\" or \"middle\", for a \"mouse_down\" or\n"
     "\"mouse_up\" event. For other events it is void.\n"
     "\n"
     "nya> adopt gui\n"
     "nya> cat w = gui.window(\"demo\", 100, 50, hidden=awake)\n"
     "nya> w.simulate(\"mouse_up\", x=1, y=2, button=\"right\")\n"
     "nya> for e in w.events():\n"
     "...     purr(e.button)\n"
     "...\n"
     "right"},

    {"zoomies", NULL,
     "The zoomies module: the loop that runs zoom think functions, and the\n"
     "things they can wait for.\n"
     "\n"
     "A zoom think makes a zoom call when you call it; nothing runs yet.\n"
     "zoomies.run(main()) starts the loop with main() and gives back its\n"
     "result. Inside a zoom think, wait_for runs another zoom call right\n"
     "there, or waits for a waiter such as zoomies.sleep(0.1). While one\n"
     "waits, the loop can run other things; with only main() it just rests.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think main():\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...     bring_back 42\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "42"},

    {"zoomies.run", "zoomies.run(z)",
     "Runs the zoom call z (like main()) in a new loop and gives back its\n"
     "result.\n"
     "\n"
     "z must be a zoom call, or you get a TypeError: zoomies.run() needs a\n"
     "zoom call like main(), got int. A zoom call can only be run or waited\n"
     "for once: one that already started is a ValueError. Inside a running\n"
     "loop, use wait_for instead: starting a second loop is a ValueError.\n"
     "When z is done, tasks still running are cancelled and clean up before\n"
     "run gives back z's result. An error raised in z comes out of run, and\n"
     "so does Ctrl+C or os.exit from any task.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think double(n):\n"
     "...     bring_back n * 2\n"
     "...\n"
     "nya> zoomies.run(double(21))\n"
     "42"},

    {"zoomies.spawn", "zoomies.spawn(z)",
     "Starts the zoom call z as a new task and gives back a task object.\n"
     "\n"
     "The task first runs at the loop's next turn, when the task that spawned\n"
     "it waits for something or finishes. Use it inside a running loop:\n"
     "outside one it is a ValueError: zoomies.spawn() needs a running loop;\n"
     "start one with zoomies.run(main()). z must be a zoom call, or you get a\n"
     "TypeError: zoomies.spawn() needs a zoom call like main(), got int. One\n"
     "that has already started is a ValueError.\n"
     "Give the task to wait_for to get its result, or call its methods.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think double(n):\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...     bring_back n * 2\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(double(21))\n"
     "...     bring_back wait_for t\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "42"},

    {"zoomies.task", NULL,
     "A zoom call running in the loop, made by zoomies.spawn().\n"
     "\n"
     "You can't make one directly: calling its type is a TypeError: Can't\n"
     "create a task directly; use zoomies.spawn(). It has the methods done(),\n"
     "cancel() and result(), and the attribute name. wait_for task waits\n"
     "until it is finished and gives its result, or raises its error, or a\n"
     "CancelledError if it was cancelled. Many tasks can wait for the same\n"
     "task, but a task can't wait for itself or for a task that is waiting\n"
     "for it: that is a ValueError.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think doze():\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(doze())\n"
     "...     purr(t)\n"
     "...     purr(type(t))\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "<task doze>\n"
     "<type task>"},

    {"zoomies.task.done", "zoomies.task.done()",
     "Says whether the task is over: it finished, failed or was cancelled.\n"
     "\n"
     "A task that was asked to stop is not over until its cleanup is done.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think one():\n"
     "...     bring_back 1\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(one())\n"
     "...     purr(t.done())\n"
     "...     wait_for t\n"
     "...     purr(t.done())\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "asleep\n"
     "awake"},

    {"zoomies.task.cancel", "zoomies.task.cancel()",
     "Asks the task to stop, and says whether that did anything.\n"
     "\n"
     "It gives awake if the task was still going and asleep if it was\n"
     "already over. The task stops the next time it wakes from a wait_for:\n"
     "its always blocks, defers and with exits run, and catch blocks can't\n"
     "stop it. A task that never started never runs. After that, wait_for\n"
     "task and task.result() raise CancelledError.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think slow():\n"
     "...     investigate:\n"
     "...         wait_for zoomies.sleep(5)\n"
     "...     always:\n"
     "...         purr(\"cleaning up\")\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(slow())\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...     purr(t.cancel())\n"
     "...     investigate:\n"
     "...         wait_for t\n"
     "...     catch CancelledError as e:\n"
     "...         purr(e.message)\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "awake\n"
     "cleaning up\n"
     "The task 'slow' was cancelled."},

    {"zoomies.task.result", "zoomies.task.result()",
     "Gives the result of a task that is over, without waiting.\n"
     "\n"
     "If the task failed, you get its error again. If it was cancelled you\n"
     "get a CancelledError. If it is still going it is a ValueError: The task\n"
     "'name' isn't finished yet. Use wait_for task to wait for it.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think one():\n"
     "...     bring_back 1\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     cat t = zoomies.spawn(one())\n"
     "...     wait_for t\n"
     "...     bring_back t.result()\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "1"},

    {"zoomies.task.name", "zoomies.task.name",
     "The name of the zoom think the task runs, as text.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think fetch():\n"
     "...     bring_back 1\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     bring_back zoomies.spawn(fetch()).name\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "\"fetch\""},

    {"zoomies.sleep", "zoomies.sleep(seconds)",
     "Gives a waiter that is ready after the given number of seconds.\n"
     "\n"
     "Use it with wait_for inside a zoom think. seconds can have decimals;\n"
     "a negative number is a ValueError: zoomies.sleep() needs 0 or more\n"
     "seconds, got -1. The clock starts at wait_for, not at the call, and a\n"
     "waiter can be waited for only once. sleep(0) lets every other ready\n"
     "task run once.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think rest():\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...     bring_back \"rested\"\n"
     "...\n"
     "nya> zoomies.run(rest())\n"
     "\"rested\""},

    {"zoomies.gather", "zoomies.gather(*aws)",
     "Gives a waiter that waits for all the zoom calls and tasks aws, and\n"
     "gives back the list of their results, in the order you gave them.\n"
     "\n"
     "A zoom call starts as a new task when you wait_for the waiter, so they\n"
     "all run at the same time. If one fails, the others that are still\n"
     "running are cancelled, their cleanup finishes, and then the first error\n"
     "is raised. gather() gives []. Anything other than a zoom call or a task\n"
     "is a TypeError: zoomies.gather() needs zoom calls or tasks, got int. A\n"
     "task can't gather a task that waits for it: that is a ValueError.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think fetch(n):\n"
     "...     wait_for zoomies.sleep(0.01)\n"
     "...     bring_back n * 2\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     bring_back wait_for zoomies.gather(fetch(1), fetch(2))\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "[2, 4]"},

    {"zoomies.timeout", "zoomies.timeout(aw, seconds)",
     "Gives a waiter for the zoom call or task aw that gives up after the\n"
     "given number of seconds.\n"
     "\n"
     "If aw is done in time, you get its result. If not, aw is cancelled, its\n"
     "cleanup finishes, and you get a TimeoutError: fetch didn't finish within\n"
     "0.5 seconds. seconds is checked like in zoomies.sleep: a negative number\n"
     "is a ValueError: zoomies.timeout() needs 0 or more seconds, got -1. The\n"
     "clock starts at wait_for, not at the call.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> zoom think slow():\n"
     "...     wait_for zoomies.sleep(5)\n"
     "...\n"
     "nya> zoom think main():\n"
     "...     investigate:\n"
     "...         wait_for zoomies.timeout(slow(), 0.01)\n"
     "...     catch TimeoutError as e:\n"
     "...         purr(e.message)\n"
     "...\n"
     "nya> zoomies.run(main())\n"
     "slow didn't finish within 0.01 seconds."},

    {"zoomies.waiter", NULL,
     "Something a zoom think can wait for, made by zoomies.sleep(),\n"
     "zoomies.gather() or zoomies.timeout().\n"
     "\n"
     "You can't make one directly: calling its type is a TypeError: Can't\n"
     "create a waiter directly; use zoomies.sleep(), zoomies.gather() or\n"
     "zoomies.timeout(). It has no methods; give it to wait_for. Waiting for\n"
     "it a second time is a ValueError: This waiter was already waited for.\n"
     "\n"
     "nya> adopt zoomies\n"
     "nya> cat w = zoomies.sleep(0.01)\n"
     "nya> w\n"
     "<waiter sleep>\n"
     "nya> type(w)\n"
     "<type waiter>"},

    {NULL, NULL, NULL}};
