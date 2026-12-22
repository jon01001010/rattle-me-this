# Promises in `.nb` files

A promise says what must be true of a function's answer. It is a comment, so NB, the interpreter and the kernel don't change.
**You write it in NB's words, and the tool turns it into NEos's own numbers for them**, and back:

```
// ensures get result get alo eqz get ahi eqz and eq
// ensures 3 2 3 0 26 3 1 26 30 20
```

`get` takes a slot: the parameters from 0, then `result`. The promise holds if it gives 1. Both forms can be proved.

```sh
python3 promises.py numbers FILE.nb     # words to numbers
python3 promises.py words FILE.nb       # numbers to words
python3 promises.py prove FILE.nb       # needs: pip install z3-solver
python3 test_promises.py [NBCALL]
```

| It says | Meaning |
|---|---|
| PROVED | True for every input |
| BROKEN | False, with an input that shows it |
| SAYS NOTHING | No answer could break it, so it is worth nothing |
| NOT TRIED, NOT SETTLED | The code has something that the tool doesn't know, or the solver gave up |
| REFUSED | It isn't a proper promise |

## Two ways to check

- **Prove, on a PC.** This covers every input at once.
- **Fuzz, on the Pi (not built yet).** A promise is NB, so the kernel's interpreter can run it after the function, on many inputs. It can
  find a mistake, but not show that there is none. Awkward numbers matter: with one word of `i64_lt_s` changed, 100,000 random inputs
  found nothing, and inputs that were half awkward (0, 1, -1, the largest and the smallest) found it.

## What it can't do yet

Only code that runs straight through, with 32-bit whole numbers: no `if`, loop, call, memory, global or float. A promise can't yet speak of
a value from before the call, or of every address. A proof rests on Z3 and on this tool's description of NB's words, which the test
compares with NEos's interpreter. `compare64.nb` holds six functions from NEos's `i64.nb`, unchanged, with promises added.
