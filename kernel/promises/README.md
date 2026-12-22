# Promises in `.nb` files

A promise says what has to be true of a function. It is a comment, so NB, the interpreter and the kernel don't change.

| Promise | What it says | Where it goes |
|---|---|---|
| `requires` | What has to be true before the call | Before the code |
| `ensures` | What is true of the answer | Before the code |
| `keeps` | What is true at the start of every round | Right after `loop` |
| `shrinks` | What gets smaller every round, so that the loop ends | Right after `loop`. A function that calls itself needs one before its code. |

`keeps` and `shrinks` only help the proof. A caller needs only the first two.

## The numbers

A promise names a **question**, a **size** (32 or 64) and **where the values are**. The questions have NEos's own numbers:

```
// ensures 22 64 0 2          the answer is "less than, signed, 64 bits, of the values at 0 and 2"
// ensures lt 64 alo blo      the same in words
```

A place is a parameter's or local's position, from 0. A 64-bit value takes two, the low half first. Negative numbers are special:

| Number | Word | Means |
|---|---|---|
| `-1 N` | `number N` | The number N itself |
| `-2` | `answer` | What the function gives |
| `-3 P` | `before P` | The value of P from before the call |
| `-4 G` | `global NAME` | The module's global G, counted from 0 |
| `-5 P` | `at P` | The number in memory at the address P |
| `-6 P` | `byte P` | The byte in memory at the address P |

They can be combined: `-3 -5 0` is what was in memory, before the call, at the address in the first parameter.

- With one more value than the question needs, that last one has to equal it: `keeps 12 32 0 2 3` is "the value at 3 is that at 0 times that at 2".
- Without it, `ensures` is about the answer. In `requires` and `keeps`, or if `ensures` names the answer, the question itself has to be true:
  `requires 21 32 1 -1 0` is "the value at 1 isn't 0".
- Maths wraps around, as in NB.
- To say something about memory or a global in a function that gives an answer, use steps:
  `ensures get global budget get before global budget get answer sub eq`.
- If no question fits, write it out in NB's steps, which have to leave 1. It then starts with `get` or `push`. `i64_fits_s32` does this.

### Stretches of memory

NB has no words for these, so their numbers are beyond NEos's own. Their size is 8, for bytes.

| Number | Word | Says |
|---|---|---|
| `100 8 P N ..` | `only` | Since the call, memory changed only in the N bytes from P (any number of such pairs) |
| `101 8 P N V` | `filled` | The N bytes from P are all V |
| `102 8 P N Q` | `copied` | The N bytes from P are what was at Q before the call |
| `103 8 P N` | `inside` | The N bytes from P lie inside the module's memory |
| `104 8 P N Q M` | `apart` | The N bytes from P and the M bytes from Q don't overlap |

So "a guest's write only ever changes that guest's own memory" is `ensures 100 8 0 1`: see `pm_guest_put` in `memory.nb`. That promise says
where it writes, and not what.

## Calls

- A caller relies on what the called function **ensures**, and never on its code. It has to prove what that function **requires**.
- A function with no `ensures` is checked in place, as if its code stood where the call is.
- A proof is worth no more than what it relies on. If a called function isn't proved, the caller gets RESTS ON.

`compare64.nb` has six functions from NEos's `i64.nb`, unchanged, with promises added. `loops.nb` shows all four promises, and `memory.nb` shows calls, globals and memory.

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
| PROVED | True for every input that it requires. It also ends, and no division, load or store stops the module. |
| RESTS ON | The same, but it relies on a function that isn't proved |
| IF IT ENDS | The same, but a loop or a recursion has no `shrinks`, so it might never end |
| BROKEN | False, with an input that shows it |
| NOT PROVED | Something after a loop or a call fails. The code is wrong, or the `keeps` or `ensures` relied on says too little. |
| NO ENSURES | It has promises, but none about what it does. It's checked where it is called. |
| SAYS NOTHING, NEVER TRUE | No answer could break the `ensures`, or no call could keep the `requires` |
| NOT SETTLED | The solver gave up |
| NOT TRIED | The code has something that the tool doesn't know |
| REFUSED | A promise isn't a proper one, or is in the wrong place |

## What it doesn't do

- It doesn't know floats, `mem_grow`, strings, or calls to the kernel and to other modules.
- **A `requires` is checked only for callers in the same file.** For an exported function, nothing makes another module keep it.
- NEos gives each call a budget of instructions, at most 256 calls inside each other, and memory only while the device has some. A proof says
  nothing of running out of these.
- It assumes that a module's memory starts at address 0. NEos can give a desktop slot a part further up.
- It doesn't warn of a promise that leaves something out, and can't. Only a person can see that.
- It says nothing of the native compiler. It describes what the interpreter does.

A proof rests on Z3 and on this tool's own description of NB and of the questions. The test compares these with NEos's interpreter
(random programs too, with calls and memory, but no loops) and with Python's whole numbers, and plants mistakes in the code.

A fuzz module for the Pi isn't built yet. It would ask the same questions about many inputs, and could find a mistake but not show that
there is none. Awkward numbers matter there: with one word of `i64_lt_s` changed, 100,000 random inputs found nothing, and inputs that
were half awkward (0, 1, -1, the largest and the smallest) found it.
