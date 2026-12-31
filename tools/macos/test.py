import os
import plistlib
import shutil
import signal
import subprocess
import sys
import tempfile
import time


def main(given):
    work = os.path.realpath(tempfile.mkdtemp())
    try:
        subprocess.run(["ditto", "-x", "-k", given, work + "/app"], check=True)
        app = work + "/app/SuperPaperFlip.app"
        assert sorted(os.listdir(work + "/app")) == ["SuperPaperFlip.app", "recomplauncher.json"], "the package holds something else"
        subprocess.run(["codesign", "--verify", "--deep", "--strict", "--verbose=2", app], check=True)
        info = plistlib.load(open(app + "/Contents/Info.plist", "rb"))
        assert info["CFBundleExecutable"] == "superpaperflip" and os.path.exists(app + "/Contents/Resources/superpaperflip.icns"), "the app does not name its program"
        os.makedirs(work + "/home")
        program = subprocess.Popen([app + "/Contents/MacOS/superpaperflip"], env=dict(os.environ, HOME=work + "/home"))
        time.sleep(15)
        assert program.poll() is None, "the program ended by itself: %s" % program.returncode
        program.send_signal(signal.SIGTERM)
        assert program.wait(30) == 0, "the program ended with %s" % program.returncode
    finally:
        shutil.rmtree(work, ignore_errors=True)
    print("ok")


if __name__ == "__main__":
    main(sys.argv[1])
