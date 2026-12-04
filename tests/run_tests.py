"""Check all five OS lessons in QEMU using Python's standard library."""
import os
from pathlib import Path
import select
import re
import subprocess
import time


def read_until(process, expected):
    output = b""
    deadline = time.monotonic() + 15
    while expected not in output:
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Timed out waiting for {expected!r}: {output!r}")
        readable, _, _ = select.select([process.stdout], [], [], 0.1)
        if readable:
            chunk = os.read(process.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"QEMU stopped unexpectedly: {output!r}")
            output += chunk
    return output


def main():
    project = Path(__file__).resolve().parent.parent
    process = subprocess.Popen(
        ["qemu-system-i386", "-kernel", "kernel.elf", "-m", "64M",
         "-serial", "stdio", "-display", "none", "-monitor", "none",
         "-no-reboot"],
        cwd=project, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
    )
    try:
        read_until(process, b"kacchiOS> ")
        # Repeat all lessons to detect leaks and interrupt-state mistakes.
        for run in range(2):
            for command, marker in [(b"memtest", b"ALL MEMORY TESTS PASSED"),
                                    (b"proctest", b"ALL PROCESS TESTS PASSED"),
                                    (b"schedtest", b"ALL SCHEDULER TESTS PASSED"),
                                    (b"timertest", b"ALL TIMER TESTS PASSED"),
                                    (b"bonustest", b"ALL BONUS TESTS PASSED")]:
                process.stdin.write(command + b"\r")
                process.stdin.flush()
                output = read_until(process, b"kacchiOS> ")
                print(output.decode(errors="replace").replace("\r", ""), end="")
                if marker not in output or b"FAIL:" in output:
                    raise RuntimeError(f"{command!r} run {run + 1} failed")

        for quantum in (1, 3):
            process.stdin.write(f"quantum {quantum}\r".encode())
            process.stdin.flush()
            output = read_until(process, b"kacchiOS> ")
            if f"Time quantum: {quantum} ticks".encode() not in output:
                raise RuntimeError("The quantum console command did not update the setting")
            process.stdin.write(b"timedemo\r")
            process.stdin.flush()
            output = read_until(process, b"kacchiOS> ")
            for label in (b"busy-A iterations", b"busy-B iterations", b"Timer preemptions"):
                match = re.search(label + rb": (\d+)", output)
                if not match or int(match.group(1)) == 0:
                    raise RuntimeError(f"Timer demo made no progress: {output!r}")
            if b"Both workers finished without yielding." not in output:
                raise RuntimeError("Timer demo did not finish")

        for invalid in (b"0", b"101", b"-1", b"word", b"9999999999999999999", b"1.5", b""):
            process.stdin.write(b"quantum " + invalid + b"\r")
            process.stdin.flush()
            if b"Use quantum followed by 1..100 ticks." not in read_until(process, b"kacchiOS> "):
                raise RuntimeError(f"Invalid quantum was accepted: {invalid!r}")
        process.stdin.write(b"quantum\r")
        process.stdin.flush()
        if b"Time quantum: 3 ticks" not in read_until(process, b"kacchiOS> "):
            raise RuntimeError("Invalid input changed the quantum")
        process.stdin.write(b"quantum 5\r")
        process.stdin.flush()
        read_until(process, b"kacchiOS> ")

        process.stdin.write(b"procdemo\r")
        process.stdin.flush()
        output = read_until(process, b"kacchiOS> ")
        for worker in (b"worker-A", b"worker-B"):
            for state, blocks in ((b"READY", b"0"), (b"CURRENT", b"1"),
                                  (b"TERMINATED", b"0")):
                if state + b"\t" + worker + b"\t" + blocks not in output:
                    raise RuntimeError(f"Demo did not show {worker!r} as {state!r}")

        process.stdin.write(b"scheddemo\r")
        process.stdin.flush()
        output = read_until(process, b"kacchiOS> ")
        turns = [line for line in output.replace(b"\r", b"").splitlines()
                 if line.startswith((b"A turn", b"B turn", b"C turn"))]
        expected = [f"{name} turn {turn}".encode()
                    for turn in range(1, 4) for name in "ABC"]
        if turns != expected or b"All workers finished" not in output:
            raise RuntimeError(f"Unexpected scheduling order: {turns!r}")

        for command, expected_text in [
            (b"heapdemo", b"Best-fit used the 2 KB gap"),
            (b"sleepdemo", b"Sleeper: awake after"),
            (b"ipcdemo", b"Receiver: got 42 then 84"),
            (b"agingdemo", b"while the high-priority worker was still unfinished"),
            (b"policy aging", b"Policy: priority with aging"),
            (b"policy rr", b"Policy: round-robin"),
        ]:
            process.stdin.write(command + b"\r")
            process.stdin.flush()
            output = read_until(process, b"kacchiOS> ")
            if expected_text not in output or b"Demo failed" in output:
                raise RuntimeError(f"Bonus command failed: {command!r}: {output!r}")

        process.stdin.write(b"ps\r")
        process.stdin.flush()
        output = read_until(process, b"kacchiOS> ")
        if b"0\tCURRENT\tnull\t0" not in output or output.count(b"CURRENT") != 1:
            raise RuntimeError("Process listing did not show null as the only current process")

        process.stdin.write(b"memtest\r")
        process.stdin.flush()
        output = read_until(process, b"kacchiOS> ")
        if b"ALL MEMORY TESTS PASSED" not in output or b"FAIL:" in output:
            raise RuntimeError("Process demo did not restore usable memory pools")

        process.stdin.write(b"hello\r")
        process.stdin.flush()
        output = read_until(process, b"kacchiOS> ")
        if b"You typed: hello" not in output:
            raise RuntimeError("The original console echo no longer works")
        print("\nPASS: all five suites, seven demos, quantum/policy commands, listing, and echo in QEMU")
    finally:
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


if __name__ == "__main__":
    main()
