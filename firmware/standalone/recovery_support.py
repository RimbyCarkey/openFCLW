"""Shared Renode process handling for standalone recovery checks."""
import subprocess


def run_renode(renode, recipe, log, env, timeout):
    command = [renode, "--disable-gui", "--console", "-p", "-e", f"include @{recipe}"]
    # Keep the console pipe open so EOF cannot flood Renode's input queue.
    with log.open("w") as handle, subprocess.Popen(
        command, env=env, stdin=subprocess.PIPE, stdout=handle, stderr=subprocess.STDOUT,
    ) as process:
        try:
            status = process.wait(timeout=timeout)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise
        if status:
            raise subprocess.CalledProcessError(status, command)
