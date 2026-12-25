# One hour with Gijk

Thank you for helping. This tests the language Gijk, not you. When something is hard, the language or its pages need work, and
that is exactly what we want to find out.

You should know some Python. You should not know Gijk.

## Rules

- You have one hour. Stop after that, wherever you are.
- Use the pages of Gijk ([first hour](../docs/first-hour.md) and [SPEC.md](../SPEC.md)) and the messages that Gijk shows.
- Please do not use an AI assistant, and do not ask the person who gave you this. We want to know if the pages are enough.
- `gijk` must be installed before the hour starts. `gijk --version` should show a version.

## Start

Make an empty folder, go into it, and start the clock. `PATH/TO/gijk` is the folder with the source of Gijk:

```
mkdir my-test
cd my-test
python3 PATH/TO/gijk/beginner-test/test.py start
```

On Windows, write `python` instead of `python3`. This puts a file `expenses.txt` into the folder:

```text
food 12.50
bus 2.40
food 7
book twelve
film 9.99
```

Now spend about 15 minutes with [the first hour](../docs/first-hour.md), and then write one program, `expenses.gijk`, in four parts.
`gijk run expenses.gijk` runs it.

## Part 1: read the file

Read `expenses.txt`. For now, only show how many lines it has:

```text
5 lines
```

## Part 2: add up

A good line is one word and one number. Show the number of good lines and their sum with two digits after the point. For any
other line, say which one it is, and go on. The line from part 1 stays.

```text
5 lines
line 4 is wrong
4 expenses, 31.89 in total
```

## Part 3: add up each kind

After that, show the sum of each kind, sorted by name:

```text
bus: 2.40
film: 9.99
food: 19.50
```

## Part 4: ask

At the end, ask `Which one? ` and show the sum of that kind once more. For a kind that is not there, say so:

```text
Which one? food
food: 19.50
```

```text
Which one? car
nothing for car
```

## Check each part

After each part, let the script look at your program:

```
python3 PATH/TO/gijk/beginner-test/test.py check 1
```

It runs your program with another file `expenses.txt`, in a folder of its own, and shows what was expected and what came. You can
check as often as you want.

When you are stuck for more than a few minutes, please write it down. This is the most useful thing you can do:

```
python3 PATH/TO/gijk/beginner-test/test.py stuck "I did not find how to turn text into a number"
```

## The end

After part 4, or after one hour:

```
python3 PATH/TO/gijk/beginner-test/test.py finish
```

This shows everything that was recorded, and keeps it in `result.txt`. **Nothing is sent anywhere.** The file has minutes, the numbers
of the errors that Gijk showed, and your own `stuck` notes. It has no name, no date, no path and none of your code. Read it, change
what you want, and send it to the person who asked you.
