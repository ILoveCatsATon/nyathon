/* help text: keywords, the Python habit words and the topics operators, strings, templates and
 * comments. Topic pages print their text only, so each text starts with its own first
 * sentence. A habit word's text is `@see <nyathon word>`: help.c prints "Nyathon uses '<word>'
 * instead of '<habit>'." and then the page of the Nyathon word. The examples are checked by
 * `nyathon --help-examples`. */
#include "help.h"

const HelpEntry help_topics[] = {
    /* ---- variables and functions ---- */
    {"topic:cat", NULL,
     "Makes a new variable: a name that holds a value.\n"
     "\n"
     "Write cat the first time you use a name. After that, change it with a\n"
     "plain =. A type after the name (cat age: int = 3) makes Nyathon check\n"
     "the value. You can make several at once: cat a, b = 1, 2.\n"
     "\n"
     "nya> cat name = \"Mochi\"\n"
     "nya> name\n"
     "\"Mochi\"\n"
     "nya> cat age: int = 3\n"
     "nya> cat a, b = 1, 2\n"
     "nya> b\n"
     "2\n"
     "\n"
     "A value of the wrong type is a TypeError: 'age' is declared int but\n"
     "got str \"x\". Because cat is a keyword you can't name a variable cat;\n"
     "the SyntaxError suggests 'kitty'."},

    {"topic:fixed", NULL,
     "Makes a constant: a name that can never be given a new value.\n"
     "\n"
     "Use it for numbers and texts that should stay the same. The things\n"
     "inside a fixed list can still change; only the name is locked.\n"
     "\n"
     "nya> fixed LIVES = 9\n"
     "nya> LIVES * 2\n"
     "18\n"
     "\n"
     "Writing LIVES = 8 later is a TypeError: 'LIVES' is fixed and can't be\n"
     "changed."},

    {"topic:think", NULL,
     "Makes a function: a named piece of code you can run again and again.\n"
     "\n"
     "After the name come the inputs (parameters) in brackets. A parameter\n"
     "can have a default value, and you can name it when you call. Use =>\n"
     "for a one-line function. A \"\"\"string\"\"\" on the first line becomes\n"
     "the help note that help() shows.\n"
     "\n"
     "nya> think hello(name, greeting = \"Hello\"):\n"
     "...     bring_back \"{greeting}, {name}!\"\n"
     "...\n"
     "nya> hello(\"Mochi\")\n"
     "\"Hello, Mochi!\"\n"
     "nya> hello(\"Mochi\", greeting = \"Hi\")\n"
     "\"Hi, Mochi!\"\n"
     "nya> think square(x) => x * x\n"
     "nya> square(5)\n"
     "25\n"
     "\n"
     "A wrong number of inputs is a TypeError: hello() is missing argument\n"
     "'name'. Too many gives: hello() takes 1 to 2 arguments but got 3."},

    {"topic:kitten", NULL,
     "Makes a small function with no name, written on one line.\n"
     "\n"
     "kitten(x): x * 2 is a function that doubles x. It is handy when a\n"
     "function wants another function, such as map.\n"
     "\n"
     "nya> cat double = kitten(x): x * 2\n"
     "nya> double(4)\n"
     "8\n"
     "nya> list(map(kitten(n): n * 10, [1, 2, 3]))\n"
     "[10, 20, 30]"},

    {"topic:bring_back", NULL,
     "Hands a value back from a function and ends the function there.\n"
     "\n"
     "The caller gets the value in place of the call. A function that never\n"
     "reaches bring_back gives back void.\n"
     "\n"
     "nya> think add(a, b):\n"
     "...     bring_back a + b\n"
     "...\n"
     "nya> add(2, 3)\n"
     "5\n"
     "nya> think quiet():\n"
     "...     purr(\"hi\")\n"
     "...\n"
     "nya> type(quiet())\n"
     "hi\n"
     "<type void>\n"
     "\n"
     "Outside a function it is a SyntaxError: 'bring_back' can only be used\n"
     "inside a function."},

    /* ---- choices ---- */
    {"topic:if", NULL,
     "Runs a block of code only when a condition is true.\n"
     "\n"
     "The line ends with a colon and the block is indented. Add elif for\n"
     "more questions and else for everything left over.\n"
     "\n"
     "nya> cat age = 15\n"
     "nya> if age >= 18:\n"
     "...     purr(\"adult\")\n"
     "... elif age >= 13:\n"
     "...     purr(\"teenager\")\n"
     "... else:\n"
     "...     purr(\"kitten\")\n"
     "...\n"
     "teenager\n"
     "\n"
     "A short form works on one line: cat size = \"big\" if age > 5 else\n"
     "\"small\". And purr(\"hi\") if loud runs the call only when loud is\n"
     "true."},

    {"topic:elif", NULL,
     "Asks another question when the if before it was not true.\n"
     "\n"
     "Only the first block whose condition is true runs. elif needs an if\n"
     "right before it, at the same indentation.\n"
     "\n"
     "nya> cat n = 5\n"
     "nya> if n < 3:\n"
     "...     purr(\"small\")\n"
     "... elif n < 10:\n"
     "...     purr(\"medium\")\n"
     "... elif n < 100:\n"
     "...     purr(\"large\")\n"
     "...\n"
     "medium\n"
     "\n"
     "Without an if it is a SyntaxError: 'elif' needs an 'if' block right\n"
     "before it, at the same indentation."},

    {"topic:else", NULL,
     "Gives the block that runs when none of the questions above were true.\n"
     "\n"
     "It follows an if or elif (and also unless). catch and always have\n"
     "their own place in an investigate block.\n"
     "\n"
     "nya> cat fed = asleep\n"
     "nya> if fed:\n"
     "...     purr(\"purring\")\n"
     "... else:\n"
     "...     purr(\"hungry\")\n"
     "...\n"
     "hungry"},

    {"topic:unless", NULL,
     "Runs a block of code only when a condition is NOT true.\n"
     "\n"
     "unless x: means the same as if not x:. It can have an else too.\n"
     "\n"
     "nya> cat mood = \"happy\"\n"
     "nya> unless mood == \"sad\":\n"
     "...     purr(\"all fine\")\n"
     "...\n"
     "all fine"},

    /* ---- loops ---- */
    {"topic:while", NULL,
     "Repeats a block of code as long as a condition stays true.\n"
     "\n"
     "The condition is checked before every round. If it never becomes\n"
     "false the loop never ends (in the REPL, Ctrl+C stops it).\n"
     "\n"
     "nya> think countdown():\n"
     "...     cat n = 3\n"
     "...     while n > 0:\n"
     "...         purr(n)\n"
     "...         n -= 1\n"
     "...\n"
     "nya> countdown()\n"
     "3\n"
     "2\n"
     "1"},

    {"topic:until", NULL,
     "Repeats a block of code until a condition becomes true.\n"
     "\n"
     "until x: is the same as while not x:. The condition is checked before\n"
     "every round.\n"
     "\n"
     "nya> think wait_three():\n"
     "...     cat n = 0\n"
     "...     until n == 3:\n"
     "...         n += 1\n"
     "...         purr(\"tick\", n)\n"
     "...\n"
     "nya> wait_three()\n"
     "tick 1\n"
     "tick 2\n"
     "tick 3"},

    {"topic:for", NULL,
     "Goes through the items of a list, a str, a range, a dict and more,\n"
     "one at a time.\n"
     "\n"
     "The name after for holds the current item. 1..3 is the numbers 1, 2\n"
     "and 3 (both ends included); 0..<3 stops before 3.\n"
     "\n"
     "nya> for i in 1..3:\n"
     "...     purr(i)\n"
     "...\n"
     "1\n"
     "2\n"
     "3\n"
     "nya> for ch in \"hi\":\n"
     "...     purr(ch)\n"
     "...\n"
     "h\n"
     "i\n"
     "\n"
     "Looping over something that is not a collection is a TypeError: Can't\n"
     "loop over int."},

    {"topic:in", NULL,
     "Asks whether something is inside a list, str, tuple, set, dict or\n"
     "range. In a for loop it comes before the thing being looped over.\n"
     "\n"
     "not in asks the opposite. In a dict it looks at the keys.\n"
     "\n"
     "nya> 2 in [1, 2, 3]\n"
     "awake\n"
     "nya> \"z\" in \"cat\"\n"
     "asleep\n"
     "nya> 5 not in [1, 2]\n"
     "awake"},

    {"topic:repeat", NULL,
     "Runs a block of code a fixed number of times, or forever.\n"
     "\n"
     "repeat 3: runs the block three times. A plain repeat: never stops by\n"
     "itself, so end it with scratch.\n"
     "\n"
     "nya> repeat 2:\n"
     "...     purr(\"meow\")\n"
     "...\n"
     "meow\n"
     "meow\n"
     "nya> repeat:\n"
     "...     purr(\"once\")\n"
     "...     scratch\n"
     "...\n"
     "once\n"
     "\n"
     "A negative number is a ValueError: repeat needs a number that isn't\n"
     "negative, got -1."},

    {"topic:scratch", NULL,
     "Stops the loop it is in and carries on after the loop.\n"
     "\n"
     "With the name of a labelled loop (see named) it leaves that outer\n"
     "loop. scratch if x is a short form of an if around it.\n"
     "\n"
     "nya> for i in 1..10:\n"
     "...     scratch if i == 3\n"
     "...     purr(i)\n"
     "...\n"
     "1\n"
     "2\n"
     "\n"
     "Outside a loop it is a SyntaxError: 'scratch' can only be used inside\n"
     "a loop."},

    {"topic:leap", NULL,
     "Skips the rest of this round of the loop and jumps to the next round.\n"
     "\n"
     "nya> for i in 1..5:\n"
     "...     leap if i % 2 == 0\n"
     "...     purr(i)\n"
     "...\n"
     "1\n"
     "3\n"
     "5\n"
     "\n"
     "Outside a loop it is a SyntaxError: 'leap' can only be used inside a\n"
     "loop."},

    {"topic:nap", NULL,
     "Does nothing; it fills a block that has to exist but has nothing to do.\n"
     "\n"
     "A block can't be empty, so nap holds its place. It is common in a\n"
     "plan you will fill in later, and in clans with no body.\n"
     "\n"
     "nya> think todo():\n"
     "...     nap\n"
     "...\n"
     "nya> type(todo())\n"
     "<type void>"},

    /* ---- clans ---- */
    {"topic:clan", NULL,
     "Makes a new kind of thing (a class) with its own data and actions.\n"
     "\n"
     "cat lines inside a clan are fields (the data each one holds). think\n"
     "lines are methods (what it can do). born runs when you make one, and\n"
     "myself is the one being worked on. A clan with only typed fields gets\n"
     "its born for free. clan Lion(Cat): makes a Lion that starts with\n"
     "everything Cat has.\n"
     "\n"
     "nya> clan Cat:\n"
     "...     think born(name):\n"
     "...         myself.name = name\n"
     "...     think speak():\n"
     "...         bring_back \"{myself.name} says meow\"\n"
     "...\n"
     "nya> Cat(\"Tom\").speak()\n"
     "\"Tom says meow\"\n"
     "nya> clan Point:\n"
     "...     cat x: int\n"
     "...     cat y: int = 0\n"
     "...\n"
     "nya> Point(3, 4)\n"
     "Point(x=3, y=4)"},

    {"topic:breed", NULL,
     "Makes a fixed set of named choices (an enum).\n"
     "\n"
     "Each choice is a variant, such as Mood.HAPPY. A variant can carry a\n"
     "value (SLEEPY = \"zzz\"), take inputs like Circle(radius), and every\n"
     "variant has .name and .value. Looping over the breed gives all its\n"
     "variants. match works well with a breed.\n"
     "\n"
     "nya> breed Mood:\n"
     "...     HAPPY\n"
     "...     SLEEPY = \"zzz\"\n"
     "...\n"
     "nya> Mood.SLEEPY.value\n"
     "\"zzz\"\n"
     "nya> Mood.HAPPY.name\n"
     "\"HAPPY\"\n"
     "nya> for m in Mood:\n"
     "...     purr(m.name)\n"
     "...\n"
     "HAPPY\n"
     "SLEEPY"},

    {"topic:myself", NULL,
     "The clan thing that a method is working on (other languages say self).\n"
     "\n"
     "It is always there inside a method. Never write it in the parameter\n"
     "list. Use it to read and change the fields.\n"
     "\n"
     "nya> clan Counter:\n"
     "...     cat count = 0\n"
     "...     think bump():\n"
     "...         myself.count += 1\n"
     "...         bring_back myself.count\n"
     "...\n"
     "nya> cat c = Counter()\n"
     "nya> c.bump()\n"
     "1\n"
     "nya> c.bump()\n"
     "2\n"
     "\n"
     "Outside a clan's methods it is a SyntaxError: 'myself' can only be\n"
     "used inside a clan's methods."},

    {"topic:elder", NULL,
     "Calls a method of the parent clan, such as elder.born(name).\n"
     "\n"
     "Use it in a child clan to keep what the parent does and add more.\n"
     "\n"
     "nya> clan Cat:\n"
     "...     think speak():\n"
     "...         bring_back \"meow\"\n"
     "...\n"
     "nya> clan Lion(Cat):\n"
     "...     think speak():\n"
     "...         bring_back elder.speak() + \" (loudly)\"\n"
     "...\n"
     "nya> Lion().speak()\n"
     "\"meow (loudly)\"\n"
     "\n"
     "Outside a clan's methods it is a SyntaxError: 'elder' can only be used\n"
     "directly inside a clan's methods."},

    /* ---- modules ---- */
    {"topic:adopt", NULL,
     "Loads a module (a file full of ready-made tools) so you can use it.\n"
     "\n"
     "adopt math lets you write math.sqrt(16). adopt math as m renames it.\n"
     "To take just some names, use from: from math adopt sqrt. A name\n"
     "that isn't a module is an ImportError that lists where Nyathon looked.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sqrt(16)\n"
     "4.0\n"
     "nya> adopt math as m\n"
     "nya> m.pi\n"
     "3.141592653589793\n"
     "\n"
     "help(\"modules\") lists the modules that come with Nyathon."},

    {"topic:from", NULL,
     "Takes only some names out of a module: from math adopt sqrt.\n"
     "\n"
     "After that you write sqrt(9) without the module name. It is also used\n"
     "in drop from, which hands out everything from another generator.\n"
     "\n"
     "nya> from math adopt sqrt\n"
     "nya> sqrt(9)\n"
     "3.0"},

    {"topic:as", NULL,
     "Gives something a different name for a moment.\n"
     "\n"
     "It renames a module or name you adopt, the error in a catch, and the\n"
     "thing a with block opens.\n"
     "\n"
     "nya> from math adopt sqrt as root\n"
     "nya> root(25)\n"
     "5.0\n"
     "nya> investigate:\n"
     "...     purr(1 / 0)\n"
     "... catch ZeroDivisionError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "Division by zero."},

    /* ---- errors ---- */
    {"topic:investigate", NULL,
     "Tries some code and lets you deal with an error instead of stopping.\n"
     "\n"
     "If something inside raises an error, Nyathon jumps to the matching\n"
     "catch. An always block runs at the end either way. You need at least\n"
     "a catch or an always.\n"
     "\n"
     "nya> investigate:\n"
     "...     purr(int(\"abc\"))\n"
     "... catch ValueError as e:\n"
     "...     purr(\"oops:\", e.message)\n"
     "... always:\n"
     "...     purr(\"done\")\n"
     "...\n"
     "oops: Can't turn \"abc\" into an int.\n"
     "done\n"
     "\n"
     "With neither it is a SyntaxError: investigate needs a catch or always\n"
     "block."},

    {"topic:catch", NULL,
     "Handles an error that happened in the investigate block above it.\n"
     "\n"
     "Name the kind of error (ValueError), or two with | (TypeError |\n"
     "KeyError), and as e keeps it. A catch with no kind takes any error. A\n"
     "bare hiss inside a catch sends the error on.\n"
     "\n"
     "nya> investigate:\n"
     "...     purr([1][5])\n"
     "... catch IndexError | KeyError as e:\n"
     "...     purr(\"caught:\", e.message)\n"
     "...\n"
     "caught: Index 5 is out of range for a list of length 1."},

    {"topic:always", NULL,
     "Runs its block at the end of an investigate, error or no error.\n"
     "\n"
     "Use it for cleaning up, such as closing a file.\n"
     "\n"
     "nya> investigate:\n"
     "...     purr(\"working\")\n"
     "... always:\n"
     "...     purr(\"cleaning up\")\n"
     "...\n"
     "working\n"
     "cleaning up"},

    {"topic:hiss", NULL,
     "Raises an error on purpose, which stops the code unless it is caught.\n"
     "\n"
     "Give it an error value such as ValueError(\"too much\"). Your own kinds\n"
     "of error are clans that come from Error. A lone hiss inside a catch\n"
     "raises the same error again.\n"
     "\n"
     "nya> think pour(ml):\n"
     "...     if ml > 100:\n"
     "...         hiss ValueError(\"too much\")\n"
     "...     bring_back ml\n"
     "...\n"
     "nya> investigate:\n"
     "...     pour(500)\n"
     "... catch ValueError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "too much\n"
     "nya> clan Hairball(Error):\n"
     "...     nap\n"
     "...\n"
     "nya> investigate:\n"
     "...     hiss Hairball(\"cough\")\n"
     "... catch Hairball as e:\n"
     "...     purr(\"got a hairball:\", e.message)\n"
     "...\n"
     "got a hairball: cough"},

    {"topic:insist", NULL,
     "Checks that something is true, and raises an InsistError if it is not.\n"
     "\n"
     "insist n > 0, \"n must be positive\" gives an error with that message.\n"
     "The message is optional. Use it to catch mistakes early.\n"
     "\n"
     "nya> think check(n):\n"
     "...     insist n > 0, \"n must be positive\"\n"
     "...     bring_back n\n"
     "...\n"
     "nya> check(5)\n"
     "5\n"
     "nya> investigate:\n"
     "...     check(-1)\n"
     "... catch InsistError as e:\n"
     "...     purr(e.message)\n"
     "...\n"
     "n must be positive"},

    /* ---- scopes ---- */
    {"topic:pride", NULL,
     "Lets a function change a variable that lives outside it, at the top.\n"
     "\n"
     "Without pride, changing total inside a function is a NameError:\n"
     "'total' is a module variable. Write 'pride total' first.\n"
     "\n"
     "nya> cat total = 0\n"
     "nya> think add(k):\n"
     "...     pride total\n"
     "...     total += k\n"
     "...\n"
     "nya> add(5)\n"
     "nya> add(2)\n"
     "nya> total\n"
     "7"},

    {"topic:outer", NULL,
     "Lets an inner function change a variable of the function around it.\n"
     "\n"
     "The name must belong to an enclosing function, or it is a NameError:\n"
     "No enclosing function has a variable named 'x'. For top-level\n"
     "variables use pride.\n"
     "\n"
     "nya> think count():\n"
     "...     cat n = 0\n"
     "...     think step():\n"
     "...         outer n\n"
     "...         n += 1\n"
     "...     step()\n"
     "...     step()\n"
     "...     bring_back n\n"
     "...\n"
     "nya> count()\n"
     "2"},

    {"topic:shoo", NULL,
     "Removes something: a dict key, a list item, a variable.\n"
     "\n"
     "shoo d[\"key\"] takes the key out of the dict. shoo x makes the\n"
     "variable x go away, so using it afterwards is a NameError.\n"
     "\n"
     "nya> cat d = {\"a\": 1, \"b\": 2}\n"
     "nya> shoo d[\"a\"]\n"
     "nya> d\n"
     "{\"b\": 2}"},

    /* ---- cleanup and generators ---- */
    {"topic:with", NULL,
     "Opens something, runs a block, then closes it however the block ends.\n"
     "\n"
     "The usual use is a file: with open(\"notes.txt\") as f: reads it and\n"
     "closes it for you. Your own clan works too if it has enter and leave\n"
     "methods.\n"
     "\n"
     "nya> clan Door:\n"
     "...     think enter():\n"
     "...         purr(\"opened\")\n"
     "...         bring_back myself\n"
     "...     think leave(err):\n"
     "...         purr(\"closed\")\n"
     "...\n"
     "nya> with Door() as d:\n"
     "...     purr(\"inside\")\n"
     "...\n"
     "opened\n"
     "inside\n"
     "closed"},

    {"topic:defer", NULL,
     "Plans a line of code to run when the function ends, however it ends.\n"
     "\n"
     "Several defers run in reverse order: the last one planned runs first.\n"
     "\n"
     "nya> think bye():\n"
     "...     defer purr(\"one\")\n"
     "...     defer purr(\"two\")\n"
     "...     purr(\"body\")\n"
     "...\n"
     "nya> bye()\n"
     "body\n"
     "two\n"
     "one"},

    {"topic:drop", NULL,
     "Hands out a value from a function and pauses, so it can give more later.\n"
     "\n"
     "A think with drop is a generator: calling it makes something you can\n"
     "loop over, producing one value at a time. drop from gives out all the\n"
     "values of another list or generator.\n"
     "\n"
     "nya> think up(n):\n"
     "...     cat i = 1\n"
     "...     while i <= n:\n"
     "...         drop i\n"
     "...         i += 1\n"
     "...\n"
     "nya> list(up(3))\n"
     "[1, 2, 3]\n"
     "nya> think two():\n"
     "...     drop from [1, 2]\n"
     "...     drop 3\n"
     "...\n"
     "nya> list(two())\n"
     "[1, 2, 3]\n"
     "\n"
     "Outside a function it is a SyntaxError: 'drop' can only be used\n"
     "inside a function."},

    {"topic:zoom", NULL,
     "Marks a function that can wait: zoom think.\n"
     "\n"
     "Calling a zoom function runs nothing yet; it gives a zoom call. Run it\n"
     "with wait_for inside another zoom think, or hand it to zoomies.run.\n"
     "\n"
     "nya> zoom think double(n):\n"
     "...     bring_back n * 2\n"
     "...\n"
     "nya> double(4)\n"
     "<zoom double>\n"
     "nya> type(double(4))\n"
     "<type zoom>\n"
     "\n"
     "zoom must come right before think. Python's async is the same idea."},

    {"topic:wait_for", NULL,
     "Waits for a zoom call (or a task or waiter) and gives its result.\n"
     "\n"
     "wait_for only works inside a zoom think, like:\n"
     "\n"
     "    zoom think main():\n"
     "        cat r = wait_for double(4)\n"
     "        purr(r)\n"
     "\n"
     "Outside a zoom think it is a SyntaxError: 'wait_for' only works inside\n"
     "a zoom think. Python's await is the same idea. See also zoom."},

    /* ---- logic and values ---- */
    {"topic:and", NULL,
     "Is true when both sides are true.\n"
     "\n"
     "It stops early: if the left side is false, the right side is not\n"
     "looked at.\n"
     "\n"
     "nya> awake and asleep\n"
     "asleep\n"
     "nya> 3 > 1 and 2 > 1\n"
     "awake"},

    {"topic:or", NULL,
     "Is true when at least one side is true.\n"
     "\n"
     "It stops early: if the left side is true, the right side is not\n"
     "looked at.\n"
     "\n"
     "nya> awake or asleep\n"
     "awake\n"
     "nya> 1 > 2 or 2 > 3\n"
     "asleep"},

    {"topic:not", NULL,
     "Turns true into false and false into true.\n"
     "\n"
     "not in and is not are the opposites of in and is.\n"
     "\n"
     "nya> not awake\n"
     "asleep\n"
     "nya> not 5 > 10\n"
     "awake"},

    {"topic:is", NULL,
     "Asks whether two names point at the very same thing.\n"
     "\n"
     "It is mostly used to ask whether something is void. == asks whether\n"
     "two things are equal; is asks whether they are one and the same.\n"
     "\n"
     "nya> cat x = void\n"
     "nya> x is void\n"
     "awake\n"
     "nya> x is not void\n"
     "asleep\n"
     "nya> [1] == [1]\n"
     "awake\n"
     "nya> [1] is [1]\n"
     "asleep"},

    {"topic:awake", NULL,
     "The yes value: true. Its opposite is asleep.\n"
     "\n"
     "Comparisons give awake or asleep, and if and while use them.\n"
     "\n"
     "nya> 5 > 3\n"
     "awake\n"
     "nya> type(awake)\n"
     "<type bool>\n"
     "nya> bool(\"hi\")\n"
     "awake"},

    {"topic:asleep", NULL,
     "The no value: false. Its opposite is awake.\n"
     "\n"
     "Empty things, 0 and void also count as asleep in an if.\n"
     "\n"
     "nya> 5 < 3\n"
     "asleep\n"
     "nya> bool(0)\n"
     "asleep\n"
     "nya> bool([])\n"
     "asleep"},

    {"topic:void", NULL,
     "The value that means nothing is here (null in other languages).\n"
     "\n"
     "A function with no bring_back gives void, and the REPL shows nothing\n"
     "for it. a ?? b picks b when a is void, and a?.name gives void instead\n"
     "of an error when a is void.\n"
     "\n"
     "nya> type(void)\n"
     "<type void>\n"
     "nya> void ?? \"stranger\"\n"
     "\"stranger\"\n"
     "nya> cat pet = void\n"
     "nya> type(pet?.name)\n"
     "<type void>"},

    /* ---- soft keywords ---- */
    {"topic:match", NULL,
     "Compares a value with a list of patterns and runs the first that fits.\n"
     "\n"
     "Each case is one pattern: a value, a range such as 1..9, a list like\n"
     "[x, y], a breed variant, or _ for anything. It is only special at\n"
     "the start of a match; elsewhere it is an ordinary name.\n"
     "\n"
     "nya> match 5:\n"
     "...     case 1..9:\n"
     "...         purr(\"digit\")\n"
     "...     case _:\n"
     "...         purr(\"big\")\n"
     "...\n"
     "digit\n"
     "nya> breed Shape:\n"
     "...     Circle(radius)\n"
     "...     Rect(w, h)\n"
     "...\n"
     "nya> match Shape.Rect(2, 3):\n"
     "...     case Shape.Circle(r):\n"
     "...         purr(\"round\", r)\n"
     "...     case Shape.Rect(w, h):\n"
     "...         purr(\"box\", w * h)\n"
     "...\n"
     "box 6\n"
     "\n"
     "As a value, with => after each case, a missing match is a MatchError:\n"
     "No case matched int 7. See also case."},

    {"topic:case", NULL,
     "Starts one branch of a match: a pattern, then what to do.\n"
     "\n"
     "case a | b matches either; case x if x > 0 adds a condition; case x\n"
     "=> value is the short form when match gives back a value.\n"
     "\n"
     "nya> cat label = match 2:\n"
     "...     case 1 => \"one\"\n"
     "...     case 2 => \"two\"\n"
     "...     case _ => \"many\"\n"
     "...\n"
     "nya> label\n"
     "\"two\""},

    {"topic:by", NULL,
     "Sets the step of a range: 1..10 by 3 counts 1, 4, 7, 10.\n"
     "\n"
     "A negative step counts down. It is only special right after a range.\n"
     "\n"
     "nya> list(1..10 by 3)\n"
     "[1, 4, 7, 10]\n"
     "nya> list(10..0 by -5)\n"
     "[10, 5, 0]"},

    {"topic:named", NULL,
     "Gives a loop a label, so scratch or leap can name the loop to jump out.\n"
     "\n"
     "Write it after the loop line: for row in grid named rows:. Then\n"
     "scratch rows leaves the outer loop even from inside an inner one.\n"
     "\n"
     "nya> for row in [[1, 2], [3, 4]] named rows:\n"
     "...     for cell in row:\n"
     "...         scratch rows if cell == 2\n"
     "...         purr(cell)\n"
     "...\n"
     "1"},

    {"topic:operator", NULL,
     "Lets a clan decide what +, -, == and friends do for its own things.\n"
     "\n"
     "Write think operator + (other): inside the clan. The ones you can set\n"
     "are + - * / // % ** == < [] and unary -; !=, >, <= and >= come from\n"
     "== and <. A to_string method says how purr shows the thing.\n"
     "\n"
     "nya> clan Point:\n"
     "...     cat x: int\n"
     "...     cat y: int\n"
     "...     think operator +(o):\n"
     "...         bring_back Point(myself.x + o.x, myself.y + o.y)\n"
     "...     think to_string() => \"({myself.x}, {myself.y})\"\n"
     "...\n"
     "nya> purr(Point(1, 2) + Point(3, 4))\n"
     "(4, 6)"},

    /* ---- Python habit words: the text is `@see <nyathon word>` ---- */
    {"topic:def", NULL, "@see think"},
    {"topic:class", NULL, "@see clan"},
    {"topic:import", NULL, "@see adopt"},
    {"topic:try", NULL, "@see investigate"},
    {"topic:except", NULL, "@see catch"},
    {"topic:pass", NULL, "@see nap"},
    {"topic:break", NULL, "@see scratch"},
    {"topic:continue", NULL, "@see leap"},
    {"topic:finally", NULL, "@see always"},
    {"topic:lambda", NULL, "@see kitten"},
    {"topic:print", NULL, "@see purr"},
    {"topic:input", NULL, "@see meow"},
    {"topic:True", NULL, "@see awake"},
    {"topic:False", NULL, "@see asleep"},
    {"topic:None", NULL, "@see void"},
    {"topic:self", NULL, "@see myself"},
    {"topic:return", NULL, "@see bring_back"},
    {"topic:raise", NULL, "@see hiss"},
    {"topic:del", NULL, "@see shoo"},
    {"topic:yield", NULL, "@see drop"},
    {"topic:global", NULL, "@see pride"},
    {"topic:nonlocal", NULL, "@see outer"},
    {"topic:assert", NULL, "@see insist"},
    {"topic:async", NULL, "@see zoom"},
    {"topic:await", NULL, "@see wait_for"},

    /* ---- topics ---- */
    {"topic:operators", NULL,
     "The signs that calculate and compare, listed from the most common.\n"
     "\n"
     "  + - * /       add, subtract, multiply, divide (/ is always a float)\n"
     "  //  %  **     divide and round down, remainder, power\n"
     "  == != < > <= >=   compare (they can be chained: 1 < x < 10)\n"
     "  and or not    logic;  in, not in, is, is not   membership, identity\n"
     "  & | ^ ~ << >> bits: and, or, xor, flip, shift left, shift right\n"
     "  ??  ?.  ?[]   void-friendly: a ?? b, a?.name, a?[0]\n"
     "  |>            pipe: x |> f means f(x)\n"
     "  :=            name a value as you use it: (n := 5) + 1\n"
     "  += -= *= /= //= %= **= ?\?=    change a variable in place\n"
     "\n"
     "nya> 7 / 2\n"
     "3.5\n"
     "nya> 7 // 2\n"
     "3\n"
     "nya> -7 % 3\n"
     "2\n"
     "nya> 2 ** 10\n"
     "1024\n"
     "nya> 1 < 5 < 10\n"
     "awake\n"
     "nya> 5 & 3\n"
     "1\n"
     "nya> void ?? \"stranger\"\n"
     "\"stranger\"\n"
     "nya> [1, 4, 9] |> sum\n"
     "14\n"
     "nya> think grow():\n"
     "...     cat k = 5\n"
     "...     k += 2\n"
     "...     k *= 3\n"
     "...     bring_back k\n"
     "...\n"
     "nya> grow()\n"
     "21\n"
     "\n"
     "Mixing things that don't go together is a TypeError: Can't use '+'\n"
     "with bool and int."},

    {"topic:strings", NULL,
     "Text is written between double or single quotes, and it never changes.\n"
     "\n"
     "Strings can span lines with three quotes. Special characters start\n"
     "with a backslash: \\n new line, \\t tab, \\\" quote, \\u{1F431} any\n"
     "character by its code. r\"...\" is a raw string that keeps backslashes\n"
     "as they are. Positions start at 0 and negative ones count from the\n"
     "end. help(str) lists what a str can do.\n"
     "\n"
     "nya> \"ab\" + \"cd\"\n"
     "\"abcd\"\n"
     "nya> \"na\" * 2\n"
     "\"nana\"\n"
     "nya> \"cat\"[0]\n"
     "\"c\"\n"
     "nya> \"cat\"[-1]\n"
     "\"t\"\n"
     "nya> \"concatenate\"[2:5]\n"
     "\"nca\"\n"
     "nya> \"cat\"[::-1]\n"
     "\"tac\"\n"
     "nya> \"a\" in \"cat\"\n"
     "awake\n"
     "nya> purr(r\"C:\\new\\folder\")\n"
     "C:\\new\\folder\n"
     "nya> purr(\"a\\tb\")\n"
     "a\tb\n"
     "\n"
     "See also help(\"templates\") for putting values inside a string."},

    {"topic:templates", NULL,
     "Puts values inside a string: anything in {braces} is worked out.\n"
     "\n"
     "Every normal string does this, with no f in front. After a colon you\n"
     "can format: {x:.2f} two decimals, {n:>5} right-aligned in 5, {n:05}\n"
     "zero-filled, {n:,} thousands commas, {n:x} hex. {x=} shows the name\n"
     "and the value. {{ and }} write a real brace. r\"...\" turns it off.\n"
     "\n"
     "nya> cat k = 5\n"
     "nya> \"Hello, {k}!\"\n"
     "\"Hello, 5!\"\n"
     "nya> \"{k + 1}\"\n"
     "\"6\"\n"
     "nya> \"{k=}\"\n"
     "\"k=5\"\n"
     "nya> \"{3.14159:.2f}\"\n"
     "\"3.14\"\n"
     "nya> \"{7:>5}|\"\n"
     "\"    7|\"\n"
     "nya> \"{1234567:,}\"\n"
     "\"1,234,567\"\n"
     "nya> \"{{literal}}\"\n"
     "\"{literal}\"\n"
     "\n"
     "A stray brace is an error. An empty {} is a SyntaxError that\n"
     "suggests {{ }} or r\"...\". A brace that never closes, as in \"{x\", is\n"
     "a SyntaxError: Unterminated string. JSON such as '{\"a\": 1}' is read\n"
     "as a format, so it is a ValueError: Bad format spec ' 1' for str.\n"
     "Write {{ }} or use r\"...\" for JSON."},

    {"topic:comments", NULL,
     "Notes for people that Nyathon ignores.\n"
     "\n"
     "# starts a comment that runs to the end of the line. #= starts a\n"
     "block comment that ends at =# and can hold more #= =# inside it. A #\n"
     "inside a string is just text. A string on the first line of a think,\n"
     "clan or file is a help note instead: help() shows it.\n"
     "\n"
     "nya> 2 + 3 # explains the sum\n"
     "5\n"
     "nya> 2 #= inline =# + 3\n"
     "5\n"
     "nya> \"# not a comment\"\n"
     "\"# not a comment\"\n"
     "nya> think hi():\n"
     "...     \"\"\"Says hi.\"\"\"\n"
     "...     purr(\"hi\")\n"
     "...\n"
     "nya> hi()\n"
     "hi\n"
     "\n"
     "The note is not run. help(hi) now shows the note under the line\n"
     "think hi()."},

    {NULL, NULL, NULL}};
