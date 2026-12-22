#!/usr/bin/env python3
"""Compares each C program's results on this computer and on an emulated Cortex-A53. See README.md."""
import concurrent.futures, pathlib, re, subprocess, sys, tempfile

HERE = pathlib.Path(__file__).resolve().parent / "programs"
FLAGS = ["-O2", "-w", "-static", "-ffp-contract=off"]
TARGETS = {
    "host": (["gcc"], []),
    "a53": (["aarch64-linux-gnu-gcc", "-mcpu=cortex-a53", "-mfix-cortex-a53-843419", "-mfix-cortex-a53-835769"],
            ["qemu-aarch64", "-cpu", "cortex-a53"]),
}
# A call's kind: its result's letter, and its arguments' (l, i, d, f as in the call lists; v is no result, s is text).
# An `o` call also prints, and what it prints is compared too.
KINDS = {"i": "ii", "f": "ff", "g": "if", "u": "fi", "v": "vi", "s": "si", "o": "ii"}
HELPERS = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static double h_d(const char *s) {
  if (strncmp(s, "bits:", 5)) return strtod(s, 0);
  unsigned long long b = strtoull(s + 5, 0, 0); double d; memcpy(&d, &b, 8); return d;
}
static void h_l(int n, long long v) { printf("%d %llx\n", n, (unsigned long long)v); fflush(stdout); }
static void h_f(int n, double v) { unsigned long long b; memcpy(&b, &v, 8);
  if (v != v) printf("%d nan\n", n); else printf("%d %llx\n", n, b); fflush(stdout); }
static void h_s(int n, const char *s) { printf("%d ", n); if (!s) printf("null"); else for (; *s; s++) printf("%02x", (unsigned char)*s);
  printf("\\n"); fflush(stdout); }
"""
# What some of the programs import.
IMPORTS = {
    "p11_import": "int host_twice(int x) { return 2 * x + 1; }\nint host_apply(int (*f)(int), int x) { return f(x); }\n",
}

def argument(kind, text):
    if kind in "df":
        return ("(float)" if kind == "f" else "") + f'h_d("{text}")'
    return ("(int)" if kind == "i" else "") + f'strtoll("{text}", 0, 0)'

def driver(name):
    body, calls, skipped = [], [], 0
    for line in (HERE / f"{name}.calls").read_text().splitlines():
        words = line.split()
        if not words or line.startswith("#"):
            continue
        if words[0] == "t":
            skipped += 1
            continue
        if words[0] == "l":
            _, function, signature, *arguments = words
            result, kinds = signature[0], signature[1:]
        elif words[0] in KINDS:
            _, function, *arguments = words
            result, kind = KINDS[words[0]]
            kinds = kind * len(arguments)
        else:
            raise ValueError(f"unknown call: {line}")
        if len(kinds) != len(arguments):
            raise ValueError(f"wrong number of arguments: {line}")
        call = f"{function}({', '.join(map(argument, kinds, arguments))})"
        number = len(calls)
        calls.append(line)
        show = {"v": f'{call}; printf("{number} done\\n"); fflush(stdout)', "d": f"h_f({number}, {call})",
                "f": f"h_f({number}, (float){call})", "s": f"h_s({number}, {call})", "i": f"h_l({number}, (int){call})", "l": f"h_l({number}, {call})"}
        body.append(f"  {show[result]};")
    source = f'#include "{HERE / name}.c"\n{HELPERS}\n{IMPORTS.get(name, '')}\nint main(void) {{\n' + "\n".join(body) + "\n  return 0;\n}\n"
    return source, calls, skipped

def check(name):
    """Returns a verdict, how many calls were compared and skipped, and what went wrong."""
    try:
        source, calls, skipped = driver(name)
        outputs = {}
        with tempfile.TemporaryDirectory() as folder:
            folder = pathlib.Path(folder)
            (folder / "main.c").write_text(source)
            for target, (compiler, runner) in TARGETS.items():
                built = subprocess.run([*compiler, *FLAGS, "main.c", "-o", target, "-lm"], cwd=folder,
                                       capture_output=True, text=True, timeout=120)
                if built.returncode:
                    errors = re.findall(r"(?:error: |undefined reference).*", built.stderr)
                    return "UNBUILT", 0, skipped, f"{target}: {(errors or [built.stderr[-200:]])[0]}"
                ran = subprocess.run([*runner, f"./{target}"], cwd=folder, capture_output=True, timeout=60)
                outputs[target] = (ran.stdout.splitlines(), ran.returncode)
    except (ValueError, subprocess.TimeoutExpired) as error:
        return "ERROR", 0, 0, str(error)
    (host, host_status), (arm, arm_status) = outputs["host"], outputs["a53"]
    if host_status:
        return "ERROR", 0, skipped, f"the host's program ended with {host_status}"
    if (host, host_status) == (arm, arm_status):
        return "PASS", len(calls), skipped, ""
    for left, right in zip(host, arm):
        if left != right:
            number = left.split()[0]
            call = calls[int(number)] if number.isdigit() and int(number) < len(calls) else "output"
            return "DIFFER", len(calls), skipped, f"{call}: host {left!r}, a53 {right!r}"
    return "DIFFER", len(calls), skipped, f"a53 ended with {arm_status} after {len(arm)} of {len(host)} lines"

def main():
    names = sys.argv[1:] or sorted((p.stem for p in HERE.glob("p*.c")), key=lambda n: int(re.match(r"p(\d+)", n)[1]))
    totals, compared, left_out = {}, 0, 0
    with concurrent.futures.ThreadPoolExecutor(2) as pool:
        for name, (verdict, calls, skipped, detail) in zip(names, pool.map(check, names)):
            totals[verdict] = totals.get(verdict, 0) + 1
            compared += calls
            left_out += skipped
            if verdict != "PASS":
                print(f"{verdict:8} {name}: {detail}")
    print(", ".join(f"{count} {verdict}" for verdict, count in sorted(totals.items())),
          f"({compared} calls compared, {left_out} skipped)")
    return set(totals) != {"PASS"}

if __name__ == "__main__":
    sys.exit(main())
