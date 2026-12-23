#!/usr/bin/env python3
"""Breaks the loop on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../break.py.

    whole/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`whole.dev`). Prove the crate itself first, by `bazel build //whole`.
"""
import pathlib, shutil, subprocess, sys

FALL = "if fall(acts, n, path, depth, bridges, used) { Turn::Failed(trap) } else { Turn::Trapped(trap) }"
STOP = "        Exit::Stopped(trap) => {\n            " + FALL
BARRED = "            if fall(acts, n, path, depth, bridges, used) { Turn::Barred(refusal) } else { Turn::Stopped(refusal) }\n"
FAULTS = [
    ("nothing changed", None, None),
    # The gate.
    ("a provider begins without the routing",
     BARRED,
     "            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Paused,\n            }\n"),
    ("a refused call begins a provider all the same",
     "            Turn::Go\n        }\n        Asked::Stop(refusal)",
     "            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Paused,\n            }\n        }\n        Asked::Stop(refusal)"),
    ("another function begins than the one routed", "n, function.owner, number, i, begin", "n, function.owner, number / 2, i, begin"),
    ("the function begins in another module than its own", "n, function.owner, number, i, begin", "n, top.who, number, i, begin"),
    ("the function begins in module 0", "n, function.owner, number, i, begin", "n, 0, number, i, begin"),
    ("it is noted as another function", "n, function.owner, number, i, begin", "n, function.owner, number, i / 2, begin"),
    ("the call is asked as another module", "second, path, depth, top.who,\n    );", "second, path, depth, 0,\n    );"),
    ("another module's names are asked for", "&names[first..last], h, &mut stack[sb..]", "&names[0..p.hosts_len], h, &mut stack[sb..]"),
    ("what was asked for isn't noted", "lb: top.lb, h,\n                        is_service: top.is_service, is_asking: false", "lb: top.lb, h: top.h,\n                        is_service: top.is_service, is_asking: false"),
    ("the interpreter begins another function than the one noted", "enter(func, &funcs[first..last]", "enter(func / 2, &funcs[first..last]"),
    ("the interpreter begins function 0", "enter(func, &funcs[first..last]", "enter(0, &funcs[first..last]"),
    ("a call that isn't open is closed", "    answer(&hosts[first..last], caller.h", "    *depth = 0;\n    answer(&hosts[first..last], caller.h"),
    ("the first function begins while another runs", "if *n != 0 || depth != 0 {", "if depth != 0 {"),
    ("the first function begins while calls are open", "if *n != 0 || depth != 0 {", "if *n != 0 {"),
    # Memory.
    ("the provider runs under the number of module 0", "&hosts[p.hosts_at..hosts_end], top.who, &mut pg", "&hosts[p.hosts_at..hosts_end], 0, &mut pg"),
    ("a module runs on the map of another", "&mut maps[p.map_at..map_end]", "&mut maps[0..p.map_len]"),
    ("a module runs on the globals of another", "&mut globals[p.globals_at..globals_end]", "&mut globals[0..p.globals_len]"),
    ("its pages are noted for module 0", "    pages[top.who] = pg;", "    pages[0] = pg;"),
    ("its pages are those of module 0", "let mut pg = pages[top.who];", "let mut pg = pages[0];"),
    ("its pages aren't noted", "    pages[top.who] = pg;\n", ""),
    ("it runs with another module's functions", "&funcs[p.funcs_at..funcs_end],\n", "&funcs[0..p.funcs_len],\n"),
    # The activations.
    ("the answer goes to the first activation", "    let caller = acts[*n - 1];", "    let caller = acts[0];"),
    ("the answer is for another function than the one asked", "&hosts[first..last], caller.h, &mut stack[sb..]", "&hosts[first..last], 0, &mut stack[sb..]"),
    ("the answer goes to the bottom of the stack", "caller.h, &mut stack[sb..], &mut sp, value", "caller.h, &mut stack[0..], &mut sp, value"),
    ("an activation that is done stays", "    *n -= 1;\n    let done = acts[*n];\n    let caller", "    let done = acts[*n];\n    let caller"),
    ("the first function is done, and stays", "        *n = 0;\n        rest(bridges, used);", "        rest(bridges, used);"),
    ("a trap leaves the calls open", STOP, "        Exit::Stopped(trap) => {\n            *n = 0;\n            Turn::Trapped(trap)"),
    ("a trap leaves everything as it is", STOP, "        Exit::Stopped(trap) => {\n            Turn::Trapped(trap)"),
    ("a provider that can't begin leaves the calls open",
     "                            " + FALL, "                            *n = 0;\n                            Turn::Trapped(trap)"),
    ("a call that can't go leaves the caller running", BARRED, "            Turn::Stopped(refusal)\n"),
    ("closing all calls closes one", "    while *depth > 0 {\n        finish", "    if *depth > 0 {\n        finish"),
    ("the provider's numbers are past the caller's stack", "let begin = top.sb + top.sp - given;", "let begin = top.sb + top.sp;"),
    ("the provider's open functions begin in the caller's", "given, top.cb + top.cd,\n", "given, top.cb,\n"),
    ("the provider's locals begin past what the caller uses", "top.lb + taken,\n", "top.lb + taken + 1,\n"),
    ("the newest activation gets all open functions", "&mut calls[top.cb..], &mut cd,", "&mut calls[0..], &mut cd,"),
    ("the provider's blocks begin in the caller's", "&mut areas[top.cb * 32..]", "&mut areas[top.cb..]"),
    ("the newest activation gets all blocks", "&mut areas[top.cb * 32..]", "&mut areas[0..]"),
    ("it gets the whole stack", "        &mut stack[top.sb..], &mut sp,", "        &mut stack[0..], &mut sp,"),
    ("one activation too many", "\n    if *n >= acts.len() {\n        return Some", "\n    if *n > acts.len() {\n        return Some"),
    ("a module that isn't there begins", "    if who >= progs.len() {\n        return Some(Trap::BadFunction);\n    }\n", ""),
    # The bridge.
    ("the texts are carried into module 0", "stage, top.who, function.owner,\n", "stage, top.who, 0,\n"),
    ("the texts are read out of module 0", "stage, top.who, function.owner,\n", "stage, 0, function.owner,\n"),
    ("the copy goes into the caller's memory", "match write(to, pg, &mut maps[q.map_at..to_end]", "match write(from, pg, &mut maps[q.map_at..to_end]"),
    ("the copy goes through the map of module 0", "match write(to, pg, &mut maps[q.map_at..to_end]", "match write(to, pg, &mut maps[0..q.map_len]"),
    ("the copy goes below the bridge", "frames, bytes, start, &stage[0..job.total])", "frames, bytes, 0, &stage[0..job.total])"),
    ("the copy may end past the bridge", "start > b.top || job.total > b.top - start {", "start > b.top {"),
    ("what is free in the bridge isn't moved up", "            used[to] = start + job.total;\n", ""),
    ("the next call's texts go where this one's are", "            used[to] = start + job.total;\n", "            used[to] = start;\n"),
    ("texts are carried when the routing said Stop",
     "        Asked::Stop(refusal) => {\n",
     "        Asked::Stop(refusal) => {\n            carry(progs, bridges, &kinds[0..0], pages, maps, frames, bytes, used, &mut stack[0..0], &mut pieces[0..4], stage, top.who, 0);\n"),
    ("a module's bytes change when the routing said Stop", "        Asked::Stop(refusal) => {\n", "        Asked::Stop(refusal) => {\n            bytes[0] = 255;\n"),
    ("the bridge refuses, and the call stays open", "                    finish(path, depth);\n                    settle", "                    settle"),
    ("the bridge refuses, and the provider begins all the same",
     "                    finish(path, depth);\n                    settle(host, &mut stack[sb..], &mut sp, REFUSED);\n",
     "                    launch(funcs, progs, stack, calls, locals, acts, n, function.owner, number, i, begin, given, top.cb + top.cd, top.lb + taken);\n"),
    ("what the call carried isn't noted", "                    jobs[*n] = job;\n", ""),
    ("its pieces are noted where the first call's are", "&mut pieces[slot..slot + 4], stage, top.who", "&mut pieces[0..4], stage, top.who"),
    ("the room is given back from the first call's pieces", "&pieces[slot..slot + 4], stage, jobs[*n]", "&pieces[0..4], stage, jobs[*n]"),
    ("the room is given back as the first call noted it", "&pieces[slot..slot + 4], stage, jobs[*n]", "&pieces[slot..slot + 4], stage, jobs[0]"),
    ("the room is given back to the provider", "jobs[*n], done.who, caller.who);", "jobs[*n], done.who, done.who);"),
    ("the room is given back to module 0", "jobs[*n], done.who, caller.who);", "jobs[*n], done.who, 0);"),
    ("the room is written through the map of module 0", "    give(to, pages[to], &mut maps[p.map_at..to_end]", "    give(to, pages[to], &mut maps[0..p.map_len]"),
    ("the room is written in the provider's memory", "    give(to, pages[to], &mut maps[p.map_at..to_end]", "    give(from, pages[to], &mut maps[p.map_at..to_end]"),
    ("a bridge starts again while a call into its module is open", "    if !is_running(acts, *n, done.who) {\n        if done.who < bridges.len() {\n", "    {\n        if done.who < bridges.len() {\n"),
    ("a bridge never starts again", "bridges.len() {\n            used[done.who] = bridges[done.who].base;\n", "bridges.len() {\n"),
    ("a bridge starts again in its middle", "bridges.len() {\n            used[done.who] = bridges[done.who].base;\n", "bridges.len() {\n" "            used[done.who] = bridges[done.who].base + 1;\n"),
    ("the last call is done, and the bridges stay as they are", "        *n = 0;\n        rest(bridges, used);\n", "        *n = 0;\n"),
    ("a trap leaves the bridges as they are", "        finish(path, depth);\n    }\n    rest(bridges, used);\n", "        finish(path, depth);\n    }\n"),
    ("giving up leaves the activations", "{\n    *n = 0;\n    while *depth", "{\n    while *depth"),
    ("only the first bridge starts again", "    while m < used.len() {", "    if m < used.len() {"),
    # The kernel calls in.
    ("the kernel's own call goes without the routing",
     "    let i = match send(\n        modules, places, functions, firsts, nexts, shapes, allowed, counts, second, path, depth, caller, name, given as u32,\n    ) {\n        Routed::To(i) => i,",
     "    let i = match send(\n        modules, places, functions, firsts, nexts, shapes, allowed, counts, second, path, depth, caller, name, given as u32,\n    ) {\n        Routed::To(_) => 0,"),
    ("a refused call in goes on with function 0", "            return Called::No(refusal);\n", "            0\n"),
    ("the kernel's own call is in the name of any module",
     "            if !progs[m].is_native {\n                return Called::Bad;\n            }\n            caller = m;", "            caller = m;"),
    ("a call in is counted for the native module, not for who called it", "caller = path[*depth as usize - 1].caller;", "caller = top.who;"),
    ("the kernel calls in over a module that runs", "    if !top.is_service {\n        if !top.is_asking {\n            return Called::Bad;\n        }\n    }\n", ""),
    ("another function begins than the one the kernel named", "n, to, numbers[i], i, begin, given", "n, to, numbers[i] / 2, i, begin, given"),
    ("what the kernel calls begins in the native module", "n, to, numbers[i], i, begin, given", "n, top.who, numbers[i], i, begin, given"),
    ("what the kernel calls gets the native function's numbers", "let begin = top.sb + top.sp;\n", "let begin = top.sb;\n"),
    ("the kernel's numbers are more than the stack holds", "given > 32 || given > stack.len() - begin ||", "given > 32 ||"),
    ("what the kernel calls gets the locals of who waits below", "i, begin, given, top.cb + top.cd, top.lb + taken) {\n        None => Called::Yes",
     "i, begin, given, top.cb + top.cd, 0) {\n        None => Called::Yes"),
    ("what the kernel calls gets the locals that the caller who asks uses", "i, begin, given, top.cb + top.cd, top.lb + taken) {\n        None => Called::Yes",
     "i, begin, given, top.cb + top.cd, top.lb) {\n        None => Called::Yes"),
    ("a call in that never began stays open",
     "            finish(path, depth);\n            if job.is_placed {\n                used[to]", "            if job.is_placed {\n                used[to]"),
    ("a call in that never began keeps its room", "            if job.is_placed {\n                used[to] = job.start;\n            }\n", ""),
    ("a full bridge leaves the call in open", "            finish(path, depth);\n            return Called::Full;", "            return Called::Full;"),
    ("a native function called in stays open", "        finish(path, depth);\n        return Called::Bad;", "        return Called::Bad;"),
    ("what a call in carried isn't noted", "    jobs[*n] = job;\n    match launch", "    match launch"),
    ("the kernel's text goes over the outer call's", "    let start = used[to];\n    if start < b.base || start > b.top || total >",
     "    let start = b.base;\n    if start < b.base || start > b.top || total >"),
    ("the kernel's text may end past the bridge", "start > b.top || total > b.top - start {", "start > b.top {"),
    ("the kernel's text goes into module 0", "match write(to, pages[to], &mut maps[q.map_at..to_end]", "match write(0, pages[to], &mut maps[q.map_at..to_end]"),
    ("the mark isn't moved above the kernel's text", "            used[to] = start + total;\n", ""),
    ("a number of the kernel's arrives as another", "        stack[i] = v;", "        stack[i] = v / 2;"),
    ("the kernel's answer is another than the function's", "            return Turn::Answered(value);", "            return Turn::Answered(None);"),
    ("the kernel's answer goes to whoever waits below as well", "            return Turn::Answered(value);", "            stack[0] = 0;\n            return Turn::Answered(value);"),
    ("what the kernel called stays", "            pop(acts, n, path, depth, bridges, used);\n            return", "            return"),
    ("the kernel gets the text back from module 0", "stage, jobs[*n - 1], done.who);", "stage, jobs[*n - 1], 0);"),
    ("the kernel gets the text back from the bridge's base", "    load(from, pg, &maps[p.map_at..end], frames, bytes, job.start, stage, 0, job.total);",
     "    load(from, pg, &maps[p.map_at..end], frames, bytes, 0, stage, 0, job.total);"),
    ("a trap in what the kernel called ends only that activation", "        if below.is_service {\n            return true;", "        {\n            return true;"),
    ("a trap in what the kernel called ends the native function too", "    'down: loop {\n        pop(acts, n, path, depth, bridges, used);\n",
     "    'down: loop {\n        pop(acts, n, path, depth, bridges, used);\n        if *n > 0 { *n -= 1; }\n"),
    ("the call of an activation that falls stays open", "    let done = acts[*n];\n    finish(path, depth);\n    if", "    let done = acts[*n];\n    if"),
    ("one that falls takes the outer call's room with it",
     "    if !is_running(acts, *n, done.who) {\n        if done.who < bridges.len() && done.who", "    {\n        if done.who < bridges.len() && done.who"),
    ("one that falls leaves its module's bridge as it is",
     "done.who < used.len() {\n            used[done.who] = bridges[done.who].base;\n", "done.who < used.len() {\n"),
    ("what a module called gets its answer from the kernel", "        if below.is_service || below.is_asking {\n            let", "        {\n            let"),
    ("the native function gets the answer as a module would", "        if below.is_service || below.is_asking {\n            let", "        if below.is_asking {\n            let"),
    # Who waits.
    ("a call that waits is stopped, and says that it waits", "                    return Turn::Wake(who);", "                    fall(acts, n, path, depth, bridges, used);\n                    return Turn::Wake(who);"),
    ("a call that waits is counted", "                    return Turn::Wake(who);",
     "                    counts[top.who] = Count { second, calls: 0 };\n                    return Turn::Wake(who);"),
    ("a call that waits for a module which is dead", "        if let Refusal::NotReady = refusal {\n                if let Some(who) = waiting(modules, places, functions, firsts, nexts, top.who",
     "        if let Refusal::Dead = refusal {\n                if let Some(who) = waiting(modules, places, functions, firsts, nexts, top.who"),
    ("the module that is ready is named as one that waits", "                State::Loading => Some(owner),", "                State::Ready => Some(owner),"),
    ("another module is named than the one that waits", "                State::Loading => Some(owner),", "                State::Loading => Some(0),"),
    ("the caller that waits forgets what it asked for",
     "lb: top.lb, h,\n                        is_service: top.is_service, is_asking: true", "lb: top.lb, h: 0,\n                        is_service: top.is_service, is_asking: true"),
    ("the caller that waits doesn't know that it asks",
     "lb: top.lb, h,\n                        is_service: top.is_service, is_asking: true", "lb: top.lb, h,\n                        is_service: top.is_service, is_asking: false"),
    ("another function is asked for once the module is ready", "acts, n, path, depth, top.h,\n", "acts, n, path, depth, 0,\n"),
    ("a call in that waits is noted all the same", "                    return Called::Wake(who);", "                    jobs[*n] = Carried { count: 0, total: 0, start: 0, is_placed: false };\n                    return Called::Wake(who);"),
    # The steps.
    ("a turn takes no step", "    *left -= 1;\n", ""),
    ("out of steps, and it goes on", "    if *left == 0 {\n        return Turn::Paused;\n    }\n    *left -= 1;", "    if *left > 0 {\n        *left -= 1;\n    }"),
    ("the loop goes on after the end", "            other => return other,", "            Turn::Paused => {}\n            other => return other,"),
]

if __name__ == "__main__":
    kernel = pathlib.Path(__file__).resolve().parent.parent
    copy = kernel / "whole_broken"
    bad = 0
    try:
        for name, old, new in FAULTS:
            shutil.rmtree(copy, ignore_errors=True)
            shutil.copytree(kernel / "whole", copy)
            source = copy / "src/lib.rt"
            text = source.read_text()
            if old is not None:
                assert text.count(old) == 1, (name, text.count(old))
                source.write_text(text.replace(old, new))
            run = subprocess.run(["bazel", *sys.argv[1:], "run", "//whole_broken:whole.dev"], cwd=kernel, capture_output=True, text=True)
            output = run.stdout + run.stderr
            passed, refused = "whole passes its trial" in output, "found " in output and " error" in output
            assert passed != refused, output[-3000:]
            good = passed == (old is None)
            bad += not good
            first = next((line for line in output.splitlines() if line.startswith("error")), "")
            print("ok    " if good else "WRONG ", "passes " if passed else "refused", name, "|", first[:110], flush=True)
    finally:
        shutil.rmtree(copy, ignore_errors=True)
    print(len(FAULTS) - bad, "as they should be,", bad, "not")
    sys.exit(bad > 0)
