# Promises in `.nb` files

A promise says what has to be true of a function. It is a comment, so NB, the interpreter and the kernel don't change.

| Promise | What it says | Where it goes |
|---|---|---|
| `requires` | What has to be true before the call | Before the code |
| `ensures` | What is true of the answer | Before the code |
| `keeps` | What is true at the start of every round | Right after `loop` |
| `shrinks` | What gets smaller every round, so that the loop ends | Right after `loop` |

`keeps` and `shrinks` only help the proof. A caller needs only the first two.

## The numbers

A promise names a **question**, a **size** (32 or 64) and **where the values are**. The questions have NEos's own numbers:

```
// ensures 22 64 0 2          the answer is "less than, signed, 64 bits, of the values at 0 and 2"
// ensures lt 64 alo blo      the same in words
```

A place is a parameter's or local's position, from 0. A 64-bit value takes two, the low half first. Three numbers are special:

| Number | Word | Means |
|---|---|---|
| `-1 N` | `number N` | The number N itself |
| `-2` | `answer` | What the function gives |
| `-3 P` | `before P` | A parameter's value from before the call |

- With one more value than the question needs, that last one has to equal it: `keeps 12 32 0 2 3` is "the value at 3 is that at 0 times that at 2".
- Without it, `ensures` is about the answer. In `requires` and `keeps`, or if `ensures` names the answer, the question itself has to be true:
  `requires 21 32 1 -1 0` is "the value at 1 isn't 0".
- Maths wraps around, as in NB.
- If no question fits, write it out in NB's steps, which have to leave 1. It then starts with `get` or `push`. `i64_fits_s32` does this.

`compare64.nb` has six functions from NEos's `i64.nb`, unchanged, with promises added. `loops.nb` shows all four promises.

## Using it

```sh
python3 promises.py numbers FILE.nb     # words to numbers
python3 promises.py words FILE.nb       # numbers to words
python3 promises.py prove FILE.nb       # needs: pip install z3-solver
python3 promises.py questions           # the list of questions
python3 test_promises.py [NBCALL]
```

| It says | Meaning |
|---|---|
| PROVED | True for every input that it requires. It also ends, and no division stops the module. |
| IF IT ENDS | The same, but a loop has no `shrinks`, so it might never end |
| BROKEN | False, with an input that shows it |
| NOT PROVED | Something about a loop fails. The code is wrong, or `keeps` says the wrong thing or too little. |
| SAYS NOTHING, NEVER TRUE | No answer could break the `ensures`, or no call could keep the `requires` |
| NOT SETTLED | The solver gave up |
| NOT TRIED | The code has something that the tool doesn't know |
| REFUSED | A promise isn't a proper one, or is in the wrong place |

## What it doesn't do

- It doesn't know calls, memory, globals or floats. So most modules are out of reach for now.
- **Nothing checks that a caller keeps a `requires`,** since it doesn't know calls.
- NEos gives each call a budget of instructions. A proof that a loop ends doesn't say that it ends within the budget.
- It says nothing of the native compiler. It describes what the interpreter does.

A proof rests on Z3 and on this tool's own description of NB and of the questions. The test compares these with NEos's interpreter
(random programs too, without loops) and with Python's whole numbers, and plants mistakes in the code.

A fuzz module for the Pi isn't built yet. It would ask the same questions about many inputs, and could find a mistake but not show that
there is none. Awkward numbers matter there: with one word of `i64_lt_s` changed, 100,000 random inputs found nothing, and inputs that
were half awkward (0, 1, -1, the largest and the smallest) found it.
