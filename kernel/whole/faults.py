#!/usr/bin/env python3
"""Breaks the loop on purpose, in a copy, and checks that the prover refuses each broken one. The form is that of ../break.py.

    whole/faults.py [BAZEL OPTIONS THAT GO BEFORE THE COMMAND]..

It uses the quick check (`whole.dev`). Prove the crate itself first, by `bazel build //whole`.
"""
import pathlib, shutil, subprocess, sys

STOP = "if stop(path, depth, n) { Turn::Trapped(trap) } else { Turn::Broken }\n        }\n        Exit::Done"
FAULTS = [
    ("nothing changed", None, None),
    # The gate.
    ("a provider begins without the routing",
     "        Asked::Stop(refusal) => {\n            if stop(path, depth, n) { Turn::Stopped(refusal) } else { Turn::Broken }\n        }",
     "        Asked::Stop(_) => {\n            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Broken,\n            }\n        }"),
    ("a refused call begins a provider all the same",
     "            Turn::Go\n        }\n        Asked::Stop(refusal)",
     "            match launch(funcs, progs, stack, calls, locals, acts, n, 0, 0, 0, top.sb, 0, top.cb + top.cd, top.lb) {\n"
     "                None => Turn::Go,\n                Some(_) => Turn::Broken,\n            }\n        }\n        Asked::Stop(refusal)"),
    ("another function begins than the one routed", "n, function.owner, number, i, top.sb", "n, function.owner, number / 2, i, top.sb"),
    ("the function begins in another module than its own", "n, function.owner, number, i, top.sb", "n, top.who, number, i, top.sb"),
    ("the function begins in module 0", "n, function.owner, number, i, top.sb", "n, 0, number, i, top.sb"),
    ("it is noted as another function", "n, function.owner, number, i, top.sb", "n, function.owner, number, i / 2, top.sb"),
    ("the call is asked as another module", "second, path, depth, top.who,\n    );", "second, path, depth, 0,\n    );"),
    ("another module's names are asked for", "&names[first..last], h, &mut stack[sb..]", "&names[0..p.hosts_len], h, &mut stack[sb..]"),
    ("what was asked for isn't noted", "lb: top.lb, h,\n", "lb: top.lb, h: top.h,\n"),
    ("the open call isn't looked for in the list",
     "            if *depth as usize > path.len() {\n                stop(path, depth, n);\n                return Turn::Broken;\n            }\n", ""),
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
    ("an activation that is done stays", "    *n -= 1;\n    let caller", "    let caller"),
    ("the first function is done, and stays", "        *n = 0;\n        return Turn::Done(value);", "        return Turn::Done(value);"),
    ("a trap leaves the calls open", STOP, "*n = 0;\n            Turn::Trapped(trap)\n        }\n        Exit::Done"),
    ("a trap leaves everything as it is", STOP, "Turn::Trapped(trap)\n        }\n        Exit::Done"),
    ("a provider that can't begin leaves the calls open",
     "                Some(trap) => {\n                    if stop(path, depth, n) { Turn::Trapped(trap) } else { Turn::Broken }",
     "                Some(trap) => {\n                    *n = 0;\n                    if true { Turn::Trapped(trap) } else { Turn::Broken }"),
    ("a call that can't go leaves the caller running", "if stop(path, depth, n) { Turn::Stopped(refusal) } else { Turn::Broken }", "Turn::Stopped(refusal)"),
    ("closing all calls closes one", "    while *depth > 0 {\n        match finish", "    if *depth > 0 {\n        match finish"),
    ("the provider's numbers are past the caller's stack", "top.sb + top.sp - given, given,", "top.sb + top.sp, given,"),
    ("the provider's open functions begin in the caller's", "given, top.cb + top.cd,\n", "given, top.cb,\n"),
    ("the provider's locals begin past what the caller uses", "                top.lb + used,\n", "                top.lb + used + 1,\n"),
    ("the newest activation gets all open functions", "&mut calls[top.cb..], &mut cd,", "&mut calls[0..], &mut cd,"),
    # Not here: `&mut areas[top.cb..]` for `&mut areas[top.cb * 32..]`, which passes. No contract says that the blocks an activation
    # has open are kept while another runs: `machine::run` asks nothing of what is in `areas`.
    ("it gets the whole stack", "        &mut stack[top.sb..], &mut sp,", "        &mut stack[0..], &mut sp,"),
    ("one activation too many", "    if *n >= acts.len() {", "    if *n > acts.len() {"),
    ("a module that isn't there begins", "    if who >= progs.len() {\n        return Some(Trap::BadFunction);\n    }\n", ""),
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
