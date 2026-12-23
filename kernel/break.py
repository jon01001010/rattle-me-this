#!/usr/bin/env python3
"""Breaks the proven crates on purpose, in a copy, and checks that the prover refuses each broken one.

    break.py gate|clamp|registry|bridge|memory|words|steps|machine [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`gate.dev`). Prove the crate itself first, as by `bazel build //gate`.
"""
import pathlib, shutil, subprocess, sys

KERNEL = pathlib.Path(__file__).resolve().parent
FAULTS = {"gate": [
    ("nothing changed", None, None),
    ("a new module goes straight onto domain 1", "places[id] = Place::Fenced", "places[id] = Place::Domain(1)"),
    ("accepting does nothing", "places[id] = Place::Domain(domain);", ""),
    ("accepting uses another domain", "places[id] = Place::Domain(domain)", "places[id] = Place::Domain(domain / 2)"),
    ("accepting moves module 0 too", "places[id] = Place::Domain(domain);", "places[id] = Place::Domain(domain); places[0] = Place::Domain(domain);"),
    ("any domain will do", "if its == domain {", "if its == its {"),
    ("only other domains", "if its == domain {", "if its != domain {"),
    ("the name isn't compared", "function.name == name && ", ""),
    ("the first function is skipped", "let mut i = 0;", "let mut i = 1;"),
    ("it answers with the next function", "found = Found::One(i);", "found = Found::One(i + 1);"),
    ("it never finds anything", "found = Found::One(i);", ""),
    ("of two with one name it takes the first", "return Found::Several;", "return found;"),
    ("of two with one name it takes the last", "if let Found::One(_) = found {\n                        return Found::Several;\n                    }", ""),
    ("one function is already too many", "if let Found::One(_) = found {", "if let Found::Nothing = found {"),
    ("a fenced caller gets function 0", "] else {\n        return Found::Nothing;", "] else {\n        return Found::One(0);"),
    ("a caller that doesn't exist gets function 0", "places.len() {\n        return Found::Nothing;", "places.len() {\n        return Found::One(0);"),
    ("the caller's place isn't checked to exist", "caller >= places.len()", "caller > places.len()"),
    ("the owner's place isn't checked to exist", " && function.owner < places.len()", ""),
    ("the last function is skipped", "i < functions.len()", "i + 1 < functions.len()"),
], "clamp": [
    ("nothing changed", None, None),
    ("a new second doesn't start from 0", "count.calls = 0;", ""),
    ("every call starts from 0", "if count.second != second {", "if count.second != second || true {"),
    ("one call too many", "count.calls >= clamp.budget", "count.calls > clamp.budget"),
    ("one call too few", "count.calls >= clamp.budget", "count.calls + 1 >= clamp.budget"),
    ("a budget of 0 lets nothing go", " && clamp.budget != 0", ""),
    ("an open module is held too", "Level::Open => (false,", "Level::Open => (true,"),
    ("a limited one has no budget", "Level::Limited => (true,", "Level::Limited => (false,"),
    ("a held one may change another's file", "Level::Own => (true, true,", "Level::Own => (true, false,"),
    ("a hard one has no list", "Level::Hard => (true, true, true)", "Level::Hard => (true, true, false)"),
    ("a hard one gets what isn't listed", "!call.is_listed", "call.is_listed"),
    ("calls aren't counted", "count.calls += 1;", ""),
    ("calls count twice", "count.calls += 1;", "count.calls += 1; if count.calls < 9 { count.calls += 1; }"),
    ("the count can run over", "if count.calls < 4294967295 {", "if true {"),
    ("a clamped one may change clamps", "_ => false,", "_ => true,"),
    ("33 deep", "DEEPEST: u32 = 32", "DEEPEST: u32 = 33"),
    ("full, but it goes in", "        false\n    }\n}\n\n/// Comes back", "        true\n    }\n}\n\n/// Comes back"),
    ("coming back loses two", "*depth -= 1;", "*depth = 0;"),
], "registry": [
    ("nothing changed", None, None),
    ("a new module isn't fenced", "    places[slot] = Place::Fenced;\n", ""),
    ("a new module goes onto domain 1", "places[slot] = Place::Fenced", "places[slot] = Place::Domain(1)"),
    ("a new module is ready at once", "state: State::Loading, clamp, pending", "state: State::Ready, clamp, pending"),
    ("a new module is open", "state: State::Loading, clamp, pending", "state: State::Loading, clamp: Clamp { level: clamp::Level::Open, budget: 0 }, pending"),
    ("a taken name is let in", "} else if module.name == name {\n            return Added::Taken;\n        }", "}"),
    ("a used slot is given out", "if is_free(module.state) {\n            slot = m;", "if !is_free(module.state) {\n            slot = m;"),
    ("a function for no module", " || is_free(modules[owner].state)", ""),
    ("a function twice", "} else if function.owner == owner && function.name == name {\n            return Added::Taken;\n        }", "}"),
    ("a function over another", "if function.owner == NOBODY {", "if function.owner != NOBODY {"),
    ("a function for another module", "functions[slot] = Function { owner, name }", "functions[slot] = Function { owner: 0, name }"),
    ("a busy module leaves", " || modules[id].pending != 0", ""),
    ("it leaves its functions behind", "functions[i] = Function { owner: NOBODY, name: 0 };", ""),
    ("it takes another's functions along", "if functions[i].owner == id {", "if functions[i].owner >= id {"),
    ("it leaves its place behind", "    places[id] = Place::Fenced;\n", ""),
    ("its last function stays", "    while i < functions.len() {\n        if functions", "    while i + 1 < functions.len() {\n        if functions"),
    ("a dead one comes back", "State::Loading | State::Ready => {", "State::Loading | State::Ready | State::Dead => {"),
    ("being ready opens the clamp", "clamp: module.clamp", "clamp: Clamp { level: clamp::Level::Open, budget: 0 }"),
], "bridge": [
    ("nothing changed", None, None),
    ("one byte is left behind", "    while i < n {\n        to[at + i] = read_byte(", "    while i + 1 < n {\n        to[at + i] = read_byte("),
    ("a text loses its 0", "        if value == 0 {\n            return Extent { len,", "        if value == 0 {\n            return Extent { len: len - 1,"),
    ("a cut text gets no 0", "            stage[piece.offset + piece.len - 1] = 0;\n", ""),
    ("a cut text passes as whole", "        }\n    }\n    Extent { len, has_end: false }", "        }\n    }\n    Extent { len, has_end: true }"),
    ("what isn't the caller's is let in", "        if !is_room(kind) && (from > pages * 65536 || len > pages * 65536 - from) {\n            return Taken::Refused;\n        }\n", ""),
    ("no byte can be read, but it goes on", "    if extent.len == 0 {\n        return Taken::Refused;\n    }\n", ""),
    ("a negative length counts", " || wanted >= 2147483648", ""),
    ("the callee is told the caller's length", "values[a + 1] = piece.len as u32;", "values[a + 1] = values[a + 1];"),
    ("a fifth piece", "if count >= PIECES {", "if count > PIECES {"),
    ("a fifth piece is dropped without a word", "if count >= PIECES {\n                    return None;\n                }", "if count >= PIECES {\n                    a += 1;\n                    continue;\n                }"),
    ("pieces overlap by a byte", "total += piece.len;", "total += piece.len - 1;"),
    ("room isn't cleared", "        clear(stage, piece.offset, piece.len);\n", ""),
    ("the last piece isn't fetched", "        fetch_one(me, pages, map, frames, bytes, pieces[i], stage);", "        if i + 1 < job.count { fetch_one(me, pages, map, frames, bytes, pieces[i], stage); }"),
    ("it runs over the top of the bridge", " || total > top - *used", ""),
    ("it starts below the bridge", "*used < base || ", ""),
    ("always from the base", "{ base } else { *used }", "{ base } else { base }"),
    ("the next call lands on this one", "*used = start + total;", "*used = start;"),
    ("no bridge, but the caller's address stays", "} else { NOWHERE };", "} else { values[piece.argument] };"),
    ("every argument points at the first piece", "(start + piece.offset) as u32", "start as u32"),
    ("it writes back what wasn't `out`", "        if is_room(piece.kind) {\n            match", "        if true {\n            match"),
    ("an answer isn't given", "        if is_room(piece.kind) {\n            match", "        if is_room(piece.kind) && i > 0 {\n            match"),
    ("the pieces land one byte off", "bytes, start, &stage[0..job.total])", "bytes, start + 1, &stage[0..job.total])"),
    ("no frame for the answer, but it says all is given", "Wrote::NoRoom => all = false,", "Wrote::NoRoom => {}"),
    ("no frame for the pieces, but the arguments point there", "point(pieces, job, values, false, 0);", "point(pieces, job, values, true, start);"),
], "memory": [
    ("nothing changed", None, None),
    ("a frame isn't cleared", "    clear(bytes, f * GRANULE, GRANULE);\n", ""),
    ("the last byte isn't cleared", "clear(bytes, f * GRANULE, GRANULE);", "clear(bytes, f * GRANULE, GRANULE - 1);"),
    ("another's frame is cleared too", "clear(bytes, f * GRANULE, GRANULE);", "clear(bytes, 0, GRANULE); clear(bytes, f * GRANULE, GRANULE);"),
    ("a frame that is held is given out", "        if is_free(frames[f]) {", "        if !is_free(frames[f]) {"),
    ("the last frame is never found", "while f < frames.len() {\n        if is_free", "while f + 1 < frames.len() {\n        if is_free"),
    ("the frame isn't marked", "    frames[f] = Frame::Held(me, g);\n", ""),
    ("the frame is marked as module 0's", "frames[f] = Frame::Held(me, g)", "frames[f] = Frame::Held(0, g)"),
    ("the map isn't told", "    map[g] = Some(f);\n", ""),
    ("the next frame goes into the map", "map[g] = Some(f);", "map[g] = Some(f + 1);"),
    ("a granule that is held gets a new frame", "    if let Some(_) = map[g] {\n        return true;\n    }\n", ""),
    ("the last granule isn't held", "while g <= last {", "while g < last {"),
    ("a byte goes one further", "bytes[f * GRANULE + address % GRANULE] = value;", "bytes[f * GRANULE + (address + 1) % GRANULE] = value;"),
    ("a byte is read one further", "        bytes[f * GRANULE + address % GRANULE]\n", "        bytes[f * GRANULE + (address + 1) % GRANULE]\n"),
    ("what isn't held reads 1", "    } else {\n        0\n    }", "    } else {\n        1\n    }"),
    ("one byte past the end is let in", "address <= size && n <= size - address", "address <= size && n <= size - address + 1"),
    ("the last byte is refused", "address <= size && n <= size - address", "address <= size && n < size - address"),
    ("the length isn't looked at", "address <= size && n <= size - address", "address <= size"),
    ("no room, but it says done", "return Wrote::NoRoom;", "return Wrote::Done;"),
    ("a refused read fills with zeros", "    if !is_inside(pages, address, n) {\n        return false;", "    if !is_inside(pages, address, n) {\n        if n > 0 { to[0] = 0; }\n        return false;"),
    ("it grows past its map", " || after * EACH > map.len()", ""),
    ("it grows past the most", " || after > MOST", ""),
    ("it leaves its frames behind", "            frames[f] = Frame::Free;\n", ""),
    ("it takes all frames along", "        if is_held_by(frames[f], me) {", "        if !is_free(frames[f]) {"),
    ("its map stays", "        map[g] = None;\n", ""),
], "words": [
    ("nothing changed", None, None),
    ("two words change places", "10 => Word::Add,\n        11 => Word::Sub,", "10 => Word::Sub,\n        11 => Word::Add,"),
    ("a word isn't known", "        36 => Word::GeU,\n", ""),
    ("an unknown one is", "36 => Word::GeU,", "36 | 37 => Word::GeU,"),
    ("add stops instead of going round", "a.wrapping_add(b)", "a + b"),
    ("add stays at the most", "a.wrapping_add(b)", "a.saturating_add(b)"),
    ("sub the other way", "a.wrapping_sub(b)", "b.wrapping_sub(a)"),
    ("the smallest by -1 has an answer", "            if a == HALF && b == 4294967295 {\n                return Answer::TooLarge;\n            }\n", ""),
    ("div forgets the sign", "with_sign((a < HALF) != (b < HALF), size(a) / size(b))", "size(a) / size(b)"),
    ("div has the sign of a", "with_sign((a < HALF) != (b < HALF)", "with_sign(a >= HALF"),
    ("mod has the sign of b", "with_sign(a >= HALF, size(a) % size(b))", "with_sign(b >= HALF, size(a) % size(b))"),
    ("minus 0 isn't 0", "if is_below && size != 0 {", "if is_below && size != 1 {"),
    ("lt without the sign", "if (a < HALF) == (b < HALF) { a < b } else { b < HALF }", "a < b"),
    ("lt the wrong way for two signs", "{ a < b } else { b < HALF }", "{ a < b } else { a < HALF }"),
    ("le is lt", "Word::Le => truth(!is_less(b, a))", "Word::Le => truth(is_less(a, b))"),
    ("ge_u is gt_u", "truth(a >= b)", "truth(a > b)"),
    ("or is xor", "a | b", "a ^ b"),
    ("shifts by 32 and more give 0", "Word::Shl => a << (b % 32)", "Word::Shl => if b < 32 { a << b } else { 0 }"),
    ("shr lets zeros in", "if a < HALF { a >> (b % 32) } else { !(!a >> (b % 32)) }", "a >> (b % 32)"),
    ("a division by 0 gives 0", "Word::DivU => {\n            if b == 0 {\n                return Answer::ByZero;", "Word::DivU => {\n            if b == 0 {\n                return Answer::Is(0);"),
    ("eqz the other way", "truth(a == 0)", "truth(a != 0)"),
    ("fsub adds", "(x - y).to_bits()", "(x + y).to_bits()"),
    ("fneg leaves 0 alone", "if a < HALF { a + HALF } else { a - HALF }", "if a == 0 { 0 } else if a < HALF { a + HALF } else { a - HALF }"),
    ("i2f without the sign", "FloatCast::cast(a.cast_signed())", "FloatCast::cast(a)"),
    ("f2i without the sign", "let whole: i32 = FloatCast::cast(f32::from_bits(a));\n            whole.cast_unsigned()", "FloatCast::cast(f32::from_bits(a))"),
    ("fmin of a NaN is the other", "Real::FMin => if x.is_nan() { a }", "Real::FMin => if x.is_nan() { b }"),
    ("fmax is fmin", "else if x > y { a }", "else if x < y { a }"),
    ("fge is not flt", "Real::FGe => truth(x >= y)", "Real::FGe => truth(!(x < y))"),
], "steps": [
    ("nothing changed", None, None),
    ("load8 is load16", "42 => Op::Load(Width::One)", "42 => Op::Load(Width::Two)"),
    ("select isn't known", "        59 => Op::Select,\n", ""),
    ("a push past the end of the stack", "if *sp >= stack.len() {", "if *sp > stack.len() {"),
    ("a pop from the caller's numbers", "if *sp <= base {\n        return None;", "if *sp == 0 {\n        return None;"),
    ("a local past the last", "            if arg as usize >= locals.len() {\n                return Some(Trap::BadLocal);\n            }\n            *sp -= 1;", "            if arg as usize > locals.len() {\n                return Some(Trap::BadLocal);\n            }\n            *sp -= 1;"),
    ("tee takes the number", "locals[arg as usize] = stack[*sp - 1];", "*sp -= 1;\n            locals[arg as usize] = stack[*sp];"),
    ("drop with nothing there", "Op::Drop => {\n            if has < 1 {", "Op::Drop => {\n            if *sp < 1 {"),
    ("the two numbers change places", "work(word, stack[*sp - 2], stack[*sp - 1])", "work(word, stack[*sp - 1], stack[*sp - 2])"),
    ("select the other way", "if stack[*sp - 1] == 0 {", "if stack[*sp - 1] != 0 {"),
    ("select takes one too few", "            *sp -= 2;\n        }\n        Op::MemSize", "            *sp -= 1;\n        }\n        Op::MemSize"),
    ("load forgets the offset", "let address = stack[sp - 1].wrapping_add(offset) as usize;", "let address = stack[sp - 1] as usize;"),
    ("load doesn't look where it ends", "is_inside(pages, address, size(width))", "is_inside(pages, address, 1)"),
    ("load reads the bytes backwards", "first + second * 256 + third * 65536 + fourth * 16777216", "fourth + third * 256 + second * 65536 + first * 16777216"),
    ("store takes the value as the address", "let address = stack[*sp].wrapping_add", "let address = stack[*sp + 1].wrapping_add"),
    ("store8 writes 4 bytes", "&all[..size(width)]", "&all[..4]"),
    ("a full memory is no trap", "Wrote::NoRoom => Some(Trap::OutOfMemory)", "Wrote::NoRoom => None"),
    ("a 33rd block", "if *depth >= NEST {", "if *depth > NEST {"),
    ("if goes into the wrong part", "if matches!(op, Op::If) && !taken {", "if matches!(op, Op::If) && taken {"),
    ("if without else stays open", "if other == end {", "if other != end {"),
    ("else goes to its end, not past it", "Turn::To(blocks[*depth].end as usize + 1)\n        }\n        Op::End", "Turn::To(blocks[*depth].end as usize)\n        }\n        Op::End"),
    ("a label past the last", "if arg as usize >= *depth {", "if arg as usize > *depth {"),
    ("a jump closes the loop", "*depth = target + 1;", "*depth = target;"),
    ("a loop is jumped out of", "if block.again {", "if !block.again {"),
    ("an f32 word takes one too few", "if *sp < 2 || *sp - 2 < base {\n            return Some(Trap::Underflow);\n        }\n        stack[*sp - 2] = work_real", "if *sp <= base {\n            return Some(Trap::Underflow);\n        }\n        stack[*sp - 2] = work_real"),
    ("branch always jumps", "if matches!(op, Op::Branch) && !taken {", "if matches!(op, Op::Jump) && !taken {"),
], "machine": [
    ("nothing changed", None, None),
    ("reads a number past the function", "if func.len - here.at < 5 {", "if func.len - here.at < 1 {"),
    ("the last word is past the end", "if now.at >= func.len {", "if now.at > func.len {"),
    ("one function too many open", "if *depth >= calls.len() {", "if *depth > calls.len() {"),
    ("any function's number", "    if which >= funcs.len() {\n        return Some(Trap::BadFunction);\n    }\n", ""),
    ("locals without room", "if func.params > room || func.locals > room - func.params {", "if func.params > room {"),
    ("takes numbers that aren't there", "    if *sp < under || *sp - under < func.params {\n        return Some(Trap::Underflow);\n    }\n", ""),
    ("takes the numbers of the caller's caller", "if *sp < under || *sp - under < func.params {", "if *sp < func.params {"),
    ("asks without room for the answer", "            if hosts[which].returns && *sp - hosts[which].params >= stack.len() {\n                return Next::Stop(Trap::Overflow);\n            }\n", ""),
    ("room for the answer is one short", "*sp - hosts[which].params >= stack.len()", "*sp - hosts[which].params > stack.len()"),
    ("the callee begins with open blocks", "first, areas: 0, offset: 0", "first, areas: 33, offset: 0"),
    ("asks for a function it wasn't given", "if which >= hosts.len() {", "if which > hosts.len() {"),
    ("asks without the numbers", " || *sp - here.base < hosts[which].params", ""),
    ("the last function's number is off", "*depth -= 1;\n                if", "if"),
    ("steps aren't counted", "            *left -= 1;\n", ""),
    ("writes as another module", "store(width, offset, me, *pages", "store(width, offset, me + 1, *pages"),
    ("a load of another module", "load(width, offset, me, *pages", "load(width, offset, 0, *pages"),
    ("more pages without asking", "grow(map, pages, more) { old }", "{ *pages += 1; true } { old }"),
    ("the blocks of all functions in one", "let first = (*depth - 1) * NEST;", "let first = *depth * NEST;"),
    ("the locals of the next function", "&mut locals[mine..mine + own]", "&mut locals[mine + own..mine + own + own]"),
    ("another function goes on", "calls[*depth - 1] = now;", "calls[*depth - 1] = Running { func: now.func + 1, ..now };"),
]}

crate = sys.argv[1]
FAULTS = FAULTS[crate]
copy = KERNEL / f"{crate}_broken"
bad = 0
try:
    for name, old, new in FAULTS:
        shutil.rmtree(copy, ignore_errors=True)
        shutil.copytree(KERNEL / crate, copy)
        source = copy / "src/lib.rt"
        text = source.read_text()
        if old is not None:
            assert text.count(old) == 1, (name, text.count(old))
            source.write_text(text.replace(old, new))
        run = subprocess.run(["bazel", *sys.argv[2:], "run", f"//{crate}_broken:{crate}.dev"], cwd=KERNEL, capture_output=True, text=True)
        output = run.stdout + run.stderr
        passed, refused = f"{crate} passes its trial" in output, "found " in output and " error" in output
        assert passed != refused, output[-3000:]
        good = passed == (old is None)
        bad += not good
        first = next((line for line in output.splitlines() if line.startswith("error")), "")
        print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
finally:
    shutil.rmtree(copy, ignore_errors=True)
print(len(FAULTS) - bad, "as they should be,", bad, "not")
sys.exit(bad > 0)
