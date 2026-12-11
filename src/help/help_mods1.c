/* help text: modules math, string, random, time, os and path: each module, every
 * function and constant, and the handle types time.TimeParts and time.Stopwatch with their
 * attributes. First sentence says what it does (shown in lists); examples are `nya> ` lines checked
 * by `nyathon --help-examples`. Examples avoid random, clock, machine and path-separator output. */
#include "help.h"

const HelpEntry help_mods1[] = {
    {"math", NULL,
     "The math module: square roots, rounding, trigonometry, logarithms and\n"
     "a few constants.\n"
     "\n"
     "Bring it in with adopt math, then call its tools as math.NAME. Use\n"
     "help(math.sqrt) (and so on) to read about one of them.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sqrt(9)\n"
     "3.0\n"
     "nya> math.pi\n"
     "3.141592653589793"},

    {"math.sqrt", "math.sqrt(x)",
     "Gives the square root of x, the number that times itself makes x.\n"
     "\n"
     "The answer is always a float. A negative x is a ValueError:\n"
     "math.sqrt() needs a number >= 0, got -1.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sqrt(16)\n"
     "4.0\n"
     "nya> math.sqrt(2)\n"
     "1.4142135623730951"},

    {"math.cbrt", "math.cbrt(x)",
     "Gives the cube root of x, the number that times itself three times\n"
     "makes x.\n"
     "\n"
     "Unlike sqrt, a negative x is fine.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.cbrt(27)\n"
     "3.0\n"
     "nya> math.cbrt(-8)\n"
     "-2.0"},

    {"math.pow", "math.pow(x, y)",
     "Gives x to the power y (for a whole y, x times itself y times), always\n"
     "as a float.\n"
     "\n"
     "It works like the ** operator. 0 to a negative power is a\n"
     "ZeroDivisionError: Division by zero. A negative x with a fractional y\n"
     "is a ValueError: Can't raise a negative number to a fractional power.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.pow(2, 10)\n"
     "1024.0\n"
     "nya> math.pow(2, 0.5)\n"
     "1.4142135623730951"},

    {"math.floor", "math.floor(x)",
     "Rounds x down to the whole number below it (toward minus infinity).\n"
     "\n"
     "You get an int. A negative number goes further down, so -2.1 gives -3.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.floor(2.7)\n"
     "2\n"
     "nya> math.floor(-2.1)\n"
     "-3"},

    {"math.ceil", "math.ceil(x)",
     "Rounds x up to the whole number above it (toward plus infinity).\n"
     "\n"
     "You get an int.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.ceil(2.1)\n"
     "3\n"
     "nya> math.ceil(-2.7)\n"
     "-2"},

    {"math.trunc", "math.trunc(x)",
     "Cuts off everything after the decimal point, so you always move toward\n"
     "zero.\n"
     "\n"
     "You get an int. inf and nan are a ValueError: Can't turn inf into a\n"
     "whole number.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.trunc(2.9)\n"
     "2\n"
     "nya> math.trunc(-2.9)\n"
     "-2"},

    {"math.clamp", "math.clamp(x, lo, hi)",
     "Keeps x between lo and hi: below lo gives lo, above hi gives hi.\n"
     "\n"
     "lo must not be bigger than hi, or you get a ValueError: math.clamp()\n"
     "needs lo <= hi, got lo 10 and hi 0.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.clamp(15, 0, 10)\n"
     "10\n"
     "nya> math.clamp(-5, 0, 10)\n"
     "0\n"
     "nya> math.clamp(5, 0, 10)\n"
     "5"},

    {"math.sign", "math.sign(x)",
     "Tells which side of zero x is on: -1 for negative, 0 for zero, 1 for\n"
     "positive.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sign(-7)\n"
     "-1\n"
     "nya> math.sign(0)\n"
     "0\n"
     "nya> math.sign(2.5)\n"
     "1"},

    {"math.sin", "math.sin(x)",
     "Gives the sine of x, where x is an angle in radians (pi radians is a\n"
     "half turn).\n"
     "\n"
     "Use math.radians(x) to turn degrees into radians first.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sin(0)\n"
     "0.0\n"
     "nya> round(math.sin(math.pi / 2), 3)\n"
     "1.0"},

    {"math.cos", "math.cos(x)",
     "Gives the cosine of x, where x is an angle in radians.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.cos(0)\n"
     "1.0\n"
     "nya> round(math.cos(math.pi), 3)\n"
     "-1.0"},

    {"math.tan", "math.tan(x)",
     "Gives the tangent of x, where x is an angle in radians.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.tan(0)\n"
     "0.0\n"
     "nya> round(math.tan(math.pi / 4), 3)\n"
     "1.0"},

    {"math.asin", "math.asin(x)",
     "Gives the angle in radians whose sine is x (the opposite of sin).\n"
     "\n"
     "x must be from -1 to 1, or you get a ValueError: math.asin() needs a\n"
     "number from -1 to 1, got 2.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.asin(1)\n"
     "1.5707963267948966\n"
     "nya> round(math.degrees(math.asin(0.5)), 1)\n"
     "30.0"},

    {"math.acos", "math.acos(x)",
     "Gives the angle in radians whose cosine is x (the opposite of cos).\n"
     "\n"
     "x must be from -1 to 1, like asin.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.acos(1)\n"
     "0.0\n"
     "nya> round(math.degrees(math.acos(0)), 1)\n"
     "90.0"},

    {"math.atan", "math.atan(x)",
     "Gives the angle in radians whose tangent is x (the opposite of tan).\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.atan(1)\n"
     "0.7853981633974483\n"
     "nya> round(math.degrees(math.atan(1)), 1)\n"
     "45.0"},

    {"math.atan2", "math.atan2(y, x)",
     "Gives the angle in radians of the point (x, y), looking from the\n"
     "origin.\n"
     "\n"
     "Unlike atan it knows which side the point is on, so the answer can be\n"
     "anything from -pi to pi. Note that y comes first.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.atan2(1, 1)\n"
     "0.7853981633974483\n"
     "nya> round(math.degrees(math.atan2(1, -1)), 1)\n"
     "135.0"},

    {"math.sinh", "math.sinh(x)",
     "Gives the hyperbolic sine of x.\n"
     "\n"
     "A very big x is an OverflowError: Number too big in math.sinh().\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.sinh(0)\n"
     "0.0"},

    {"math.cosh", "math.cosh(x)",
     "Gives the hyperbolic cosine of x.\n"
     "\n"
     "A very big x is an OverflowError: Number too big in math.cosh().\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.cosh(0)\n"
     "1.0"},

    {"math.tanh", "math.tanh(x)",
     "Gives the hyperbolic tangent of x, always between -1 and 1.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.tanh(0)\n"
     "0.0"},

    {"math.degrees", "math.degrees(x)",
     "Turns an angle in radians into degrees.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.degrees(math.pi)\n"
     "180.0"},

    {"math.radians", "math.radians(x)",
     "Turns an angle in degrees into radians, which is what sin and cos\n"
     "want.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.radians(180)\n"
     "3.141592653589793\n"
     "nya> round(math.sin(math.radians(30)), 3)\n"
     "0.5"},

    {"math.log", "math.log(x, base=e)",
     "Gives the logarithm of x: how many times you multiply base to reach x.\n"
     "\n"
     "With no base it is the natural logarithm (base e). x must be above 0,\n"
     "or you get a ValueError: math.log() needs a number above 0, got 0.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.log(math.e)\n"
     "1.0\n"
     "nya> math.log(8, 2)\n"
     "3.0\n"
     "nya> math.log(1000, 10)\n"
     "3.0"},

    {"math.log2", "math.log2(x)",
     "Gives the logarithm of x with base 2: how many times you double 1 to\n"
     "reach x.\n"
     "\n"
     "x must be above 0, like log.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.log2(8)\n"
     "3.0"},

    {"math.log10", "math.log10(x)",
     "Gives the logarithm of x with base 10: how many zeros a power of ten\n"
     "has.\n"
     "\n"
     "x must be above 0, or you get a ValueError: math.log10() needs a\n"
     "number above 0, got -1.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.log10(1000)\n"
     "3.0"},

    {"math.exp", "math.exp(x)",
     "Gives e (about 2.718) raised to the power x.\n"
     "\n"
     "exp is the opposite of log. A very big x is an OverflowError: Number\n"
     "too big in math.exp().\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.exp(0)\n"
     "1.0\n"
     "nya> round(math.exp(1), 3)\n"
     "2.718"},

    {"math.hypot", "math.hypot(x, y)",
     "Gives the length of the long side of a right triangle whose other\n"
     "sides are x and y.\n"
     "\n"
     "It is the same as math.sqrt(x * x + y * y), and also the distance from\n"
     "the origin to the point (x, y).\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.hypot(3, 4)\n"
     "5.0"},

    {"math.gcd", "math.gcd(a, b)",
     "Gives the biggest whole number that divides both a and b evenly.\n"
     "\n"
     "Both must be ints. A float is a TypeError: math.gcd() argument 'a'\n"
     "must be a whole number, got float.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.gcd(12, 18)\n"
     "6"},

    {"math.lcm", "math.lcm(a, b)",
     "Gives the smallest whole number that both a and b divide evenly.\n"
     "\n"
     "Both must be ints. If either is 0 the answer is 0.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.lcm(4, 6)\n"
     "12"},

    {"math.factorial", "math.factorial(n)",
     "Gives n times every whole number below it, down to 1 (5 gives\n"
     "5*4*3*2*1).\n"
     "\n"
     "n must be an int that is 0 or more (0 gives 1). The answer has to fit\n"
     "in a whole number, so math.factorial(21) is an OverflowError:\n"
     "math.factorial(21) is too big for a whole number.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.factorial(5)\n"
     "120\n"
     "nya> math.factorial(0)\n"
     "1"},

    {"math.is_nan", "math.is_nan(x)",
     "Tells whether x is nan (\"not a number\"), such as math.nan.\n"
     "\n"
     "nan is never equal to anything, even itself, so use this function to\n"
     "test for it.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.is_nan(math.nan)\n"
     "awake\n"
     "nya> math.is_nan(1.0)\n"
     "asleep\n"
     "nya> math.nan == math.nan\n"
     "asleep"},

    {"math.is_inf", "math.is_inf(x)",
     "Tells whether x is infinity (inf), positive or negative.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.is_inf(math.inf)\n"
     "awake\n"
     "nya> math.is_inf(-math.inf)\n"
     "awake\n"
     "nya> math.is_inf(5)\n"
     "asleep"},

    {"math.pi", "math.pi",
     "The number pi, about 3.14159: the distance around a circle divided by\n"
     "its width.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.pi\n"
     "3.141592653589793\n"
     "nya> math.pi * 2 ** 2\n"
     "12.566370614359172"},

    {"math.e", "math.e",
     "Euler's number e, about 2.71828, the base of the natural logarithm.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.e\n"
     "2.718281828459045"},

    {"math.tau", "math.tau",
     "The number tau, which is 2 * pi: the angle of one full turn in\n"
     "radians.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.tau\n"
     "6.283185307179586"},

    {"math.inf", "math.inf",
     "Infinity, a float bigger than every other number. Use -math.inf for\n"
     "minus infinity.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.inf > 1000000\n"
     "awake\n"
     "nya> -math.inf\n"
     "-inf"},

    {"math.nan", "math.nan",
     "nan, short for \"not a number\": the float you get when a calculation\n"
     "has no answer.\n"
     "\n"
     "It is never equal to anything, even itself. Test for it with\n"
     "math.is_nan.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.nan\n"
     "nan\n"
     "nya> math.is_nan(math.nan)\n"
     "awake"},

    {"math.abs", "math.abs(x)",
     "The same function as the built-in abs: gives a number without its\n"
     "minus sign.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.abs(-7)\n"
     "7\n"
     "nya> math.abs is abs\n"
     "awake"},

    {"math.round", "math.round(x, digits)",
     "The same function as the built-in round: rounds to the nearest whole\n"
     "number, or to digits decimals.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.round(3.14159, 2)\n"
     "3.14\n"
     "nya> math.round is round\n"
     "awake"},

    {"math.min", "math.min(*items, key=void)",
     "The same function as the built-in min: gives the smallest item.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.min(3, 1, 2)\n"
     "1\n"
     "nya> math.min is min\n"
     "awake"},

    {"math.max", "math.max(*items, key=void)",
     "The same function as the built-in max: gives the biggest item.\n"
     "\n"
     "nya> adopt math\n"
     "nya> math.max(3, 1, 2)\n"
     "3\n"
     "nya> math.max is max\n"
     "awake"},

    {"string", NULL,
     "The string module: the text tools of str as plain functions, plus sets\n"
     "of characters.\n"
     "\n"
     "Every function takes the text as its first argument, so\n"
     "string.upper(\"hi\") does the same as \"hi\".upper(). The text must be a\n"
     "str, or you get a TypeError: string.upper() argument 's' must be a\n"
     "str, got int.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.upper(\"hi\")\n"
     "\"HI\"\n"
     "nya> string.digits\n"
     "\"0123456789\""},

    {"string.upper", "string.upper(s)",
     "Returns a copy of s with every English letter written in capitals.\n"
     "\n"
     "Only the letters a-z change; accented and other letters stay as they\n"
     "were, so string.upper(\"café\") gives \"CAFé\".\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.upper(\"Mochi\")\n"
     "\"MOCHI\""},

    {"string.lower", "string.lower(s)",
     "Returns a copy of s with every English letter written in small\n"
     "letters.\n"
     "\n"
     "Only the letters a-z change; accented and other letters stay as they\n"
     "were.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.lower(\"Mochi LOVES Fish\")\n"
     "\"mochi loves fish\""},

    {"string.title", "string.title(s)",
     "Returns a copy of s where each word starts with a capital letter.\n"
     "\n"
     "Only the English letters a-z change case; accented and other letters\n"
     "stay as they were.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.title(\"the sleepy cat\")\n"
     "\"The Sleepy Cat\""},

    {"string.capitalize", "string.capitalize(s)",
     "Returns a copy of s with the first letter a capital and the rest\n"
     "small.\n"
     "\n"
     "Only the English letters a-z change case; accented and other letters\n"
     "stay as they were.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.capitalize(\"mOCHI\")\n"
     "\"Mochi\""},

    {"string.swapcase", "string.swapcase(s)",
     "Returns a copy of s where capitals become small and small become\n"
     "capitals.\n"
     "\n"
     "Only the English letters a-z change case; accented and other letters\n"
     "stay as they were.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.swapcase(\"Mochi\")\n"
     "\"mOCHI\""},

    {"string.trim", "string.trim(s)",
     "Returns a copy of s with the spaces, tabs and new lines cut off both\n"
     "ends.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.trim(\"  hi  \")\n"
     "\"hi\""},

    {"string.trim_start", "string.trim_start(s)",
     "Returns a copy of s with the spaces, tabs and new lines cut off the\n"
     "start.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.trim_start(\"  hi  \")\n"
     "\"hi  \""},

    {"string.trim_end", "string.trim_end(s)",
     "Returns a copy of s with the spaces, tabs and new lines cut off the\n"
     "end.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.trim_end(\"  hi  \")\n"
     "\"  hi\""},

    {"string.split", "string.split(s, sep=void, max=-1)",
     "Cuts s into a list of pieces, like str.split.\n"
     "\n"
     "With no sep it cuts at every run of spaces. With a sep it cuts at each\n"
     "sep. An empty sep is a ValueError: split() needs a separator that\n"
     "isn't empty.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.split(\"a b  c\")\n"
     "[\"a\", \"b\", \"c\"]\n"
     "nya> string.split(\"1,2,3\", \",\")\n"
     "[\"1\", \"2\", \"3\"]"},

    {"string.lines", "string.lines(s)",
     "Cuts s into a list with one piece for each line.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.lines(\"one\\ntwo\")\n"
     "[\"one\", \"two\"]"},

    {"string.join", "string.join(items, sep)",
     "Glues the items together into one text, with sep between them.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.join([\"a\", \"b\", \"c\"], \"-\")\n"
     "\"a-b-c\"\n"
     "nya> string.join([1, 2, 3], \", \")\n"
     "\"1, 2, 3\""},

    {"string.replace", "string.replace(s, old, new, count=-1)",
     "Returns a copy of s with every old piece of text swapped for new.\n"
     "\n"
     "An empty old is a ValueError: replace() needs something to look for\n"
     "that isn't empty.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.replace(\"cat sat\", \"at\", \"og\")\n"
     "\"cog sog\""},

    {"string.find", "string.find(s, text)",
     "Returns the position where text first appears in s, or -1 if it does\n"
     "not.\n"
     "\n"
     "Positions start at 0.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.find(\"hello\", \"l\")\n"
     "2\n"
     "nya> string.find(\"hello\", \"z\")\n"
     "-1"},

    {"string.rfind", "string.rfind(s, text)",
     "Returns the position where text last appears in s, or -1 if it does\n"
     "not.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.rfind(\"hello\", \"l\")\n"
     "3"},

    {"string.count", "string.count(s, text)",
     "Counts how many times text appears in s.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.count(\"banana\", \"a\")\n"
     "3"},

    {"string.contains", "string.contains(s, text)",
     "Tells whether text appears anywhere inside s.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.contains(\"hello\", \"ell\")\n"
     "awake\n"
     "nya> string.contains(\"hello\", \"z\")\n"
     "asleep"},

    {"string.starts_with", "string.starts_with(s, prefix)",
     "Tells whether s begins with prefix.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.starts_with(\"hello\", \"he\")\n"
     "awake"},

    {"string.ends_with", "string.ends_with(s, suffix)",
     "Tells whether s ends with suffix.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.ends_with(\"hello\", \"lo\")\n"
     "awake"},

    {"string.is_digit", "string.is_digit(s)",
     "Tells whether s is made only of the digits 0-9 (and is not empty).\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_digit(\"123\")\n"
     "awake\n"
     "nya> string.is_digit(\"12a\")\n"
     "asleep"},

    {"string.is_alpha", "string.is_alpha(s)",
     "Tells whether s is made only of letters (and is not empty).\n"
     "\n"
     "Accented and non-English characters count as letters too.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_alpha(\"abc\")\n"
     "awake\n"
     "nya> string.is_alpha(\"abc1\")\n"
     "asleep"},

    {"string.is_alnum", "string.is_alnum(s)",
     "Tells whether s is made only of letters and digits (and is not empty).\n"
     "\n"
     "Accented and non-English characters count as letters too.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_alnum(\"abc1\")\n"
     "awake\n"
     "nya> string.is_alnum(\"abc 1\")\n"
     "asleep"},

    {"string.is_space", "string.is_space(s)",
     "Tells whether s is made only of spaces, tabs and new lines (and is not\n"
     "empty).\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_space(\"  \")\n"
     "awake\n"
     "nya> string.is_space(\" a \")\n"
     "asleep"},

    {"string.is_upper", "string.is_upper(s)",
     "Tells whether the letters in s are all capitals (and there is at least\n"
     "one).\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_upper(\"ABC\")\n"
     "awake\n"
     "nya> string.is_upper(\"Abc\")\n"
     "asleep"},

    {"string.is_lower", "string.is_lower(s)",
     "Tells whether the letters in s are all small (and there is at least\n"
     "one).\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.is_lower(\"abc\")\n"
     "awake\n"
     "nya> string.is_lower(\"Abc\")\n"
     "asleep"},

    {"string.pad_left", "string.pad_left(s, width, fill=\" \")",
     "Adds fill characters to the start of s until it is width long.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.pad_left(\"7\", 3, \"0\")\n"
     "\"007\"\n"
     "nya> string.pad_left(\"7\", 3)\n"
     "\"  7\""},

    {"string.pad_right", "string.pad_right(s, width, fill=\" \")",
     "Adds fill characters to the end of s until it is width long.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.pad_right(\"ab\", 5, \".\")\n"
     "\"ab...\""},

    {"string.center", "string.center(s, width, fill=\" \")",
     "Adds fill characters to both ends of s until it is width long.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.center(\"hi\", 6, \"*\")\n"
     "\"**hi**\""},

    {"string.repeat", "string.repeat(s, n)",
     "Returns s written n times in a row.\n"
     "\n"
     "A negative n is a ValueError: repeat() needs a number that isn't\n"
     "negative, got -1.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.repeat(\"ab\", 3)\n"
     "\"ababab\""},

    {"string.reverse", "string.reverse(s)",
     "Returns s written backwards.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.reverse(\"abc\")\n"
     "\"cba\""},

    {"string.truncate", "string.truncate(s, width, suffix=\"...\")",
     "Cuts s down to at most width characters, ending with suffix when it\n"
     "was cut.\n"
     "\n"
     "A text that already fits is returned unchanged. The suffix counts\n"
     "toward the width. A width shorter than the suffix is a ValueError:\n"
     "string.truncate() width 2 is shorter than the suffix \"...\".\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.truncate(\"Hello, world\", 8)\n"
     "\"Hello...\"\n"
     "nya> string.truncate(\"Hello\", 8)\n"
     "\"Hello\"\n"
     "nya> string.truncate(\"Hello, world\", 8, \"~\")\n"
     "\"Hello, ~\""},

    {"string.format", "string.format(template, values)",
     "Fills the {name} holes in template with the entries of the dict\n"
     "values.\n"
     "\n"
     "The template must be a raw string (r\"...\") when you write it in code,\n"
     "otherwise Nyathon fills the holes itself. A name that is missing from\n"
     "values is a KeyError: Key \"x\" isn't in the dict.\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.format(r\"{name} is {age}\", {\"name\": \"Mochi\", \"age\": 3})\n"
     "\"Mochi is 3\""},

    {"string.letters", "string.letters",
     "All the English letters, small then capital, as one text.\n"
     "\n"
     "nya> adopt string\n"
     "nya> len(string.letters)\n"
     "52"},

    {"string.digits", "string.digits",
     "The ten digits as one text: \"0123456789\".\n"
     "\n"
     "nya> adopt string\n"
     "nya> string.digits\n"
     "\"0123456789\""},

    {"string.punctuation", "string.punctuation",
     "All the punctuation characters on an English keyboard as one text.\n"
     "\n"
     "nya> adopt string\n"
     "nya> len(string.punctuation)\n"
     "32\n"
     "nya> \"!\" in string.punctuation\n"
     "awake"},

    {"string.whitespace", "string.whitespace",
     "The space, tab, new line and the other blank characters as one text.\n"
     "\n"
     "nya> adopt string\n"
     "nya> \" \" in string.whitespace\n"
     "awake"},

    {"random", NULL,
     "The random module: random numbers and picks.\n"
     "\n"
     "The numbers look random but come from a recipe, so random.seed(n)\n"
     "makes them repeat exactly. They are fine for games, not for secrets.\n"
     "Examples here call random.seed(42) first so the output is always the\n"
     "same.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.randint(1, 6)\n"
     "1"},

    {"random.seed", "random.seed(n)",
     "Restarts the random numbers from the whole number n, so the same n\n"
     "always gives the same numbers.\n"
     "\n"
     "n must be an int. A float is a TypeError: random.seed() argument 'n'\n"
     "must be a whole number, got float.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.randint(1, 6)\n"
     "1\n"
     "nya> random.seed(42)\n"
     "nya> random.randint(1, 6)\n"
     "1"},

    {"random.random", "random.random()",
     "Gives a random float from 0 up to (but never including) 1.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> round(random.random(), 3)\n"
     "0.084"},

    {"random.uniform", "random.uniform(a, b)",
     "Gives a random float between a and b.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> round(random.uniform(1, 10), 3)\n"
     "1.755"},

    {"random.randint", "random.randint(a, b)",
     "Gives a random whole number from a to b, both ends included.\n"
     "\n"
     "a must not be bigger than b, or you get a ValueError: random.randint()\n"
     "needs a <= b, got a 6 and b 1.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.randint(1, 6)\n"
     "1\n"
     "nya> random.randint(1, 6)\n"
     "1\n"
     "nya> random.randint(1, 6)\n"
     "6"},

    {"random.choice", "random.choice(xs)",
     "Picks one random item from xs, which can be a list, tuple, str or\n"
     "range.\n"
     "\n"
     "An empty xs is an IndexError: random.choice() needs a non-empty list,\n"
     "tuple, str or range.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.choice([\"cat\", \"dog\", \"fish\"])\n"
     "\"cat\""},

    {"random.choices", "random.choices(xs, k)",
     "Picks k random items from xs, and the same item can be picked again.\n"
     "\n"
     "You get a list of k items.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.choices([\"heads\", \"tails\"], 4)\n"
     "[\"heads\", \"heads\", \"tails\", \"tails\"]"},

    {"random.sample", "random.sample(xs, k)",
     "Picks k different random items from xs, so no position is used twice.\n"
     "\n"
     "k can't be more than the length of xs: random.sample([1, 2], 5) is a\n"
     "ValueError: random.sample() can't take 5 items from 2.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> random.sample([1, 2, 3, 4, 5], 3)\n"
     "[3, 4, 5]"},

    {"random.shuffle", "random.shuffle(xs)",
     "Mixes up the order of a list in place and gives back nothing.\n"
     "\n"
     "It must be a list, so a tuple is a TypeError: random.shuffle()\n"
     "argument 'xs' must be a list, got tuple.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> cat xs = [1, 2, 3, 4, 5]\n"
     "nya> random.shuffle(xs)\n"
     "nya> xs\n"
     "[1, 2, 4, 5, 3]"},

    {"random.gauss", "random.gauss(mu, sigma)",
     "Gives a random float from a bell curve centred on mu, with spread\n"
     "sigma.\n"
     "\n"
     "Most results land close to mu. sigma must be 0 or more.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> round(random.gauss(0, 1), 3)\n"
     "-0.303"},

    {"random.coin", "random.coin()",
     "Flips a coin: gives awake or asleep with equal chance.\n"
     "\n"
     "nya> adopt random\n"
     "nya> random.seed(42)\n"
     "nya> type(random.coin())\n"
     "<type bool>"},

    {"time", NULL,
     "The time module: the clock, waiting, dates and stopwatches.\n"
     "\n"
     "A time is a number of seconds since 1 January 1970 (UTC), called a\n"
     "timestamp. time.now() gives the current one, time.local() and\n"
     "time.utc() turn one into year, month, day and so on, and time.format()\n"
     "and time.parse() turn it into text and back.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(0).year\n"
     "1970\n"
     "nya> time.format(\"%Y-%m-%d\", 0, awake)\n"
     "\"1970-01-01\""},

    {"time.now", "time.now()",
     "Gives the current time as a float number of seconds since 1 January\n"
     "1970.\n"
     "\n"
     "The answer changes every moment, so the example only looks at its\n"
     "type.\n"
     "\n"
     "nya> adopt time\n"
     "nya> type(time.now())\n"
     "<type float>"},

    {"time.now_ms", "time.now_ms()",
     "Gives the current time as a whole number of milliseconds since 1\n"
     "January 1970.\n"
     "\n"
     "There are 1000 milliseconds in a second.\n"
     "\n"
     "nya> adopt time\n"
     "nya> type(time.now_ms())\n"
     "<type int>"},

    {"time.sleep", "time.sleep(seconds)",
     "Waits for the given number of seconds, then carries on.\n"
     "\n"
     "seconds can have decimals (0.5 is half a second). A negative number is\n"
     "a ValueError: time.sleep() needs a number >= 0, got -1.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.sleep(0.01)"},

    {"time.monotonic", "time.monotonic()",
     "Gives a clock reading in seconds that only ever goes forward.\n"
     "\n"
     "The starting point is not meaningful, so only subtract two readings to\n"
     "measure how long something took. Unlike now() it never jumps when the\n"
     "computer's clock is changed.\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat start = time.monotonic()\n"
     "nya> time.monotonic() >= start\n"
     "awake"},

    {"time.perf_counter", "time.perf_counter()",
     "Gives a clock reading in seconds for timing things; it works like\n"
     "time.monotonic().\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat start = time.perf_counter()\n"
     "nya> time.perf_counter() >= start\n"
     "awake"},

    {"time.local", "time.local(t=void)",
     "Turns a timestamp t into the date and time on your computer's clock.\n"
     "\n"
     "With no t it uses the current time. You get a TimeParts record (year,\n"
     "month, day, hour, minute, second, weekday, yearday). A t that is too\n"
     "far in the past or future is a ValueError: Timestamp -5 is out of\n"
     "range for local time.\n"
     "\n"
     "nya> adopt time\n"
     "nya> type(time.local())\n"
     "<type TimeParts>\n"
     "nya> time.local().year >= 2026\n"
     "awake"},

    {"time.utc", "time.utc(t=void)",
     "Turns a timestamp t into the date and time in UTC, the same\n"
     "everywhere.\n"
     "\n"
     "With no t it uses the current time. You get a TimeParts record.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(0).year\n"
     "1970\n"
     "nya> time.utc(1000000000).year\n"
     "2001"},

    {"time.format", "time.format(fmt, t=void, utc=asleep)",
     "Writes a timestamp as text, following the pattern fmt.\n"
     "\n"
     "With no t it uses the current time. It shows local time unless utc is\n"
     "awake. In fmt, %Y is the year, %m the month, %d the day, %H the hour\n"
     "(0-23), %I the hour (1-12), %M the minute, %S the second, %p AM or PM,\n"
     "%A and %a the weekday name (full or short), %B and %b the month name,\n"
     "%y the two digit year, %j the day of the year and %% a percent sign.\n"
     "Anything else after a % is a ValueError: Unknown time format code\n"
     "'%Q'.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.format(\"%Y-%m-%d\", 0, awake)\n"
     "\"1970-01-01\"\n"
     "nya> time.format(\"%A %d %B %Y, %H:%M:%S\", 1000000000, awake)\n"
     "\"Sunday 09 September 2001, 01:46:40\""},

    {"time.parse", "time.parse(text, fmt, utc=asleep)",
     "Reads a date out of text following the pattern fmt, and gives a\n"
     "timestamp.\n"
     "\n"
     "fmt uses the same codes as time.format. Missing parts count as 1\n"
     "January 1970, 00:00:00. The text is read as local time unless utc is\n"
     "awake. Text that does not fit gives a ValueError: time.parse():\n"
     "\"2026-1x-01\" doesn't match the format \"%Y-%m-%d\" (at position 6).\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.parse(\"2001-09-09\", \"%Y-%m-%d\", awake)\n"
     "999993600.0\n"
     "nya> time.parse(\"2001-09-09 01:46:40\", \"%Y-%m-%d %H:%M:%S\", awake)\n"
     "1000000000.0"},

    {"time.elapsed", "time.elapsed(start)",
     "Gives how many seconds have passed since the timestamp start.\n"
     "\n"
     "It is the same as time.now() - start.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.elapsed(time.now() - 5) >= 5\n"
     "awake"},

    {"time.stopwatch", "time.stopwatch()",
     "Starts a Stopwatch that measures how long things take.\n"
     "\n"
     "Ask it with elapsed() or lap(), and restart it with reset().\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat sw = time.stopwatch()\n"
     "nya> type(sw)\n"
     "<type Stopwatch>\n"
     "nya> sw.elapsed() >= 0\n"
     "awake"},

    {"time.TimeParts", NULL,
     "A date and time split into parts, as given by time.local() and\n"
     "time.utc().\n"
     "\n"
     "It is a record: you read its parts with a dot (year, month, day, hour,\n"
     "minute, second, weekday, yearday). Changing one is an AttributeError:\n"
     "TimeParts records can't be changed. Making one yourself, by calling\n"
     "its type, is a TypeError: TimeParts records are made by time.local()\n"
     "and time.utc(); they can't be created directly.\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat p = time.utc(1000000000)\n"
     "nya> p.year\n"
     "2001\n"
     "nya> p.month\n"
     "9"},

    {"time.TimeParts.year", "time.TimeParts.year",
     "The year, such as 2001.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).year\n"
     "2001"},

    {"time.TimeParts.month", "time.TimeParts.month",
     "The month, from 1 (January) to 12 (December).\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).month\n"
     "9"},

    {"time.TimeParts.day", "time.TimeParts.day",
     "The day of the month, starting at 1.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).day\n"
     "9"},

    {"time.TimeParts.hour", "time.TimeParts.hour",
     "The hour, from 0 to 23.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).hour\n"
     "1"},

    {"time.TimeParts.minute", "time.TimeParts.minute",
     "The minute, from 0 to 59.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).minute\n"
     "46"},

    {"time.TimeParts.second", "time.TimeParts.second",
     "The second, from 0 to 59.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).second\n"
     "40"},

    {"time.TimeParts.weekday", "time.TimeParts.weekday",
     "The day of the week as a number: 0 is Monday and 6 is Sunday.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).weekday\n"
     "6"},

    {"time.TimeParts.yearday", "time.TimeParts.yearday",
     "The day of the year, where 1 January is 1.\n"
     "\n"
     "nya> adopt time\n"
     "nya> time.utc(1000000000).yearday\n"
     "252"},

    {"time.Stopwatch", NULL,
     "A stopwatch made by time.stopwatch(): it counts seconds from the\n"
     "moment it starts.\n"
     "\n"
     "You can't make one directly: calling its type, type(sw)(), is a\n"
     "TypeError: Can't create a Stopwatch directly; use time.stopwatch().\n"
     "Its methods are elapsed(), lap() and reset().\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat sw = time.stopwatch()\n"
     "nya> type(sw) == type(time.stopwatch())\n"
     "awake"},

    {"time.Stopwatch.elapsed", "time.Stopwatch.elapsed()",
     "Gives the seconds since the stopwatch was started or last reset.\n"
     "\n"
     "It does not stop or restart the stopwatch.\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat sw = time.stopwatch()\n"
     "nya> type(sw.elapsed())\n"
     "<type float>"},

    {"time.Stopwatch.lap", "time.Stopwatch.lap()",
     "Gives the seconds since the previous lap (or since the start), then\n"
     "starts a new lap.\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat sw = time.stopwatch()\n"
     "nya> sw.lap() <= sw.elapsed()\n"
     "awake"},

    {"time.Stopwatch.reset", "time.Stopwatch.reset()",
     "Starts the stopwatch again from zero and gives back nothing.\n"
     "\n"
     "nya> adopt time\n"
     "nya> cat sw = time.stopwatch()\n"
     "nya> sw.reset()\n"
     "nya> type(sw.elapsed())\n"
     "<type float>"},

    {"os", NULL,
     "The os module: facts about the computer and the program, and\n"
     "environment variables.\n"
     "\n"
     "Environment variables are named settings the computer hands to every\n"
     "program. Use help(os.env) and the other help(os.NAME) pages for\n"
     "details. Most answers depend on your computer, so the examples only\n"
     "look at types.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.platform())\n"
     "<type str>"},

    {"os.env", "os.env(name, default=void)",
     "Gives the value of the environment variable called name, or default\n"
     "(void if you give none) when there is no such variable.\n"
     "\n"
     "The answer is a str (text). name must be a str, or you get a\n"
     "TypeError: os.env() argument 'name' must be a str, got int.\n"
     "\n"
     "nya> adopt os\n"
     "nya> os.env(\"A_NAME_NOBODY_USES\", \"fallback\")\n"
     "\"fallback\""},

    {"os.set_env", "os.set_env(name, value)",
     "Sets the environment variable name to value for this program and the\n"
     "ones it starts.\n"
     "\n"
     "Giving void as the value removes the variable. A name that is empty or\n"
     "has '=' in it is a ValueError: os.set_env() name can't be empty or\n"
     "contain '='. For example:\n"
     "\n"
     "    os.set_env(\"MY_SETTING\", \"on\")\n"
     "    os.env(\"MY_SETTING\")      # \"on\""},

    {"os.env_all", "os.env_all()",
     "Gives all the environment variables as a dict of names and values.\n"
     "\n"
     "The names and values are different on every computer, so the example\n"
     "only looks at the type.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.env_all())\n"
     "<type dict>"},

    {"os.platform", "os.platform()",
     "Gives the name of the operating system: \"windows\", \"linux\", \"macos\" or\n"
     "\"unknown\".\n"
     "\n"
     "nya> adopt os\n"
     "nya> os.platform() in [\"windows\", \"linux\", \"macos\", \"unknown\"]\n"
     "awake"},

    {"os.arch", "os.arch()",
     "Gives the kind of processor the program runs on, such as \"x86_64\" or\n"
     "\"arm64\".\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.arch())\n"
     "<type str>"},

    {"os.pid", "os.pid()",
     "Gives the process id: the number the computer uses to tell running\n"
     "programs apart.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.pid())\n"
     "<type int>"},

    {"os.cwd", "os.cwd()",
     "Gives the folder the program is working in (the current working\n"
     "directory) as text.\n"
     "\n"
     "Relative paths such as \"cat.png\" are looked for in this folder.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.cwd())\n"
     "<type str>"},

    {"os.exit", "os.exit(code=0)",
     "Stops the program straight away, reporting code to the computer.\n"
     "\n"
     "0 means everything went fine; a number from 1 to 255 means something\n"
     "went wrong. A code outside 0 to 255 is a ValueError: os.exit() needs a\n"
     "code from 0 to 255, got 300. Cleanup in always blocks and defers still\n"
     "runs, and catch can't stop it. For example:\n"
     "\n"
     "    os.exit(1)"},

    {"os.cpu_count", "os.cpu_count()",
     "Gives how many processor cores the computer has.\n"
     "\n"
     "nya> adopt os\n"
     "nya> os.cpu_count() >= 1\n"
     "awake"},

    {"os.hostname", "os.hostname()",
     "Gives the name of this computer as text.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.hostname())\n"
     "<type str>"},

    {"os.username", "os.username()",
     "Gives the name of the user running the program as text.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.username())\n"
     "<type str>"},

    {"os.home", "os.home()",
     "Gives the path of the user's home folder as text.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.home())\n"
     "<type str>"},

    {"os.temp_dir", "os.temp_dir()",
     "Gives the path of the folder for temporary files as text.\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.temp_dir())\n"
     "<type str>"},

    {"os.args", "os.args",
     "The list of extra words typed after the program's name when it was\n"
     "started.\n"
     "\n"
     "It is empty when there are none. Each item is a str. For example,\n"
     "after running nyathon cat.nya one two, os.args is [\"one\", \"two\"].\n"
     "\n"
     "nya> adopt os\n"
     "nya> type(os.args)\n"
     "<type list>"},

    {"os.sep", "os.sep",
     "The character that separates folders in a path: \"\\\" on Windows and \"/\"\n"
     "elsewhere.\n"
     "\n"
     "nya> adopt os\n"
     "nya> os.sep in [\"/\", \"\\\\\"]\n"
     "awake"},

    {"os.line_sep", "os.line_sep",
     "The characters that end a line in text files on this computer.\n"
     "\n"
     "It is \"\\r\\n\" on Windows and \"\\n\" elsewhere.\n"
     "\n"
     "nya> adopt os\n"
     "nya> os.line_sep in [\"\\n\", \"\\r\\n\"]\n"
     "awake"},

    {"path", NULL,
     "The path module: working with file and folder names as text.\n"
     "\n"
     "A path is text like \"photos/cat.png\". These functions only cut and\n"
     "glue the text; they never look at your disk (except absolute and\n"
     "relative, which need the current folder). On Windows both / and \\\n"
     "separate folders.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.basename(\"photos/cat.png\")\n"
     "\"cat.png\""},

    {"path.join", "path.join(*parts)",
     "Glues the parts into one path, with the right separator between them.\n"
     "\n"
     "A part that starts at the root (like \"/b\") starts the path again.\n"
     "Every part must be a str, or you get a TypeError: path.join() argument\n"
     "'parts' must be a str, got int.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.join(\"photos\", \"cat.png\") == \"photos\" + path.sep + \"cat.png\"\n"
     "awake"},

    {"path.split", "path.split(p)",
     "Cuts a path into a tuple of (folder part, file name).\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.split(\"photos/cat.png\")\n"
     "(\"photos\", \"cat.png\")\n"
     "nya> path.split(\"cat.png\")\n"
     "(\"\", \"cat.png\")"},

    {"path.dirname", "path.dirname(p)",
     "Gives the folder part of a path, everything before the file name.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.dirname(\"photos/cat.png\")\n"
     "\"photos\""},

    {"path.basename", "path.basename(p)",
     "Gives the last part of a path, usually the file name.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.basename(\"photos/cat.png\")\n"
     "\"cat.png\""},

    {"path.stem", "path.stem(p)",
     "Gives the file name without its last extension.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.stem(\"photos/cat.png\")\n"
     "\"cat\"\n"
     "nya> path.stem(\"archive.tar.gz\")\n"
     "\"archive.tar\""},

    {"path.extension", "path.extension(p)",
     "Gives the end of the file name starting at its last dot, or \"\" if it\n"
     "has none.\n"
     "\n"
     "A name that only starts with a dot, like \".bashrc\", has no extension.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.extension(\"photos/cat.png\")\n"
     "\".png\"\n"
     "nya> path.extension(\"README\")\n"
     "\"\""},

    {"path.with_extension", "path.with_extension(p, ext)",
     "Returns the path with its extension changed to ext (give \"\" to remove\n"
     "it).\n"
     "\n"
     "ext may be written with or without a dot. A path with no file name,\n"
     "such as \"a/\", is a ValueError. So is a separator inside ext:\n"
     "path.with_extension() extension 'a/b' can't contain a separator.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.basename(path.with_extension(\"photos/cat.png\", \"jpg\"))\n"
     "\"cat.jpg\"\n"
     "nya> path.with_extension(\"cat.png\", \"\")\n"
     "\"cat\""},

    {"path.normalize", "path.normalize(p)",
     "Tidies a path: removes \".\" and doubled separators and folds \"x/..\"\n"
     "away.\n"
     "\n"
     "An empty path becomes \".\". The result uses the separator of this\n"
     "computer.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.parts(path.normalize(\"a/./b/../c\"))\n"
     "[\"a\", \"c\"]\n"
     "nya> path.normalize(\"\")\n"
     "\".\""},

    {"path.is_absolute", "path.is_absolute(p)",
     "Tells whether the path starts from the very top of the disk instead of\n"
     "the current folder.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.is_absolute(\"a/b\")\n"
     "asleep\n"
     "nya> path.is_absolute(path.absolute(\"a/b\"))\n"
     "awake"},

    {"path.absolute", "path.absolute(p)",
     "Gives the full path starting from the top of the disk, tidied up.\n"
     "\n"
     "A relative path is placed inside the current folder, so the answer\n"
     "depends on where the program runs. For example:\n"
     "\n"
     "    path.absolute(\"cat.png\")    # the current folder + cat.png\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.is_absolute(path.absolute(\"cat.png\"))\n"
     "awake"},

    {"path.parts", "path.parts(p)",
     "Cuts a path into a list of its names, one for each folder and the\n"
     "file.\n"
     "\n"
     "A path that starts at a root, like \"/\" or \"C:\\\", has the root as its\n"
     "own first item.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.parts(\"a/b/c\")\n"
     "[\"a\", \"b\", \"c\"]\n"
     "nya> path.parts(\"a/./b/../c\")\n"
     "[\"a\", \"b\", \"..\", \"c\"]"},

    {"path.relative", "path.relative(p, start=void)",
     "Gives the path to p as seen from the folder start (the current folder\n"
     "if none).\n"
     "\n"
     "Both paths are made absolute first. If they are the same place you get\n"
     "\".\". Two paths on different drives are a ValueError.\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.parts(path.relative(\"a/b/c\", \"a\"))\n"
     "[\"b\", \"c\"]\n"
     "nya> path.relative(\"a\", \"a\")\n"
     "\".\""},

    {"path.sep", "path.sep",
     "The character that separates folders in paths on this computer: \"\\\" or\n"
     "\"/\".\n"
     "\n"
     "nya> adopt path\n"
     "nya> path.sep in [\"/\", \"\\\\\"]\n"
     "awake"},

    {NULL, NULL, NULL}};
