"""Run with python3 -m unittest -v test_shell after make."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import unittest

import pexpect

PROMPT = 'CSE4100-SP-P2> '
SHELL = str(Path(__file__).resolve().with_name('myshell'))


class ShellTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.root.joinpath('filename').write_text('zAbc\nskip\nabc\n' * 200)
        self.sh = pexpect.spawn(SHELL, cwd=folder.name, encoding='utf8',
                                env=dict(os.environ, TERM='xterm', LC_ALL='C',
                                         LESSHISTFILE='-', LESS=''),
                                echo=False, timeout=5)
        self.addCleanup(self.sh.close, force=True)
        self.sh.delaybeforesend = 0.01
        self.sh.expect_exact(PROMPT)

    def cmd(self, line):
        self.sh.sendline(line)
        self.sh.expect_exact(PROMPT)
        result = self.sh.before.replace('\r', '')
        self.assertNotIn('Waitpid error', result)
        return result

    def pipeline(self):
        command = 'cat filename | grep -i "abc" | sort -r'
        expected = 'zAbc\n' * 200 + 'abc\n' * 200
        self.assertEqual(self.cmd(command), expected)
        self.assertEqual(self.cmd('echo READY'), 'READY\n')

    def test_fresh_pipeline(self):
        for _ in range(20):
            self.pipeline()

    @unittest.skipUnless(shutil.which('less'), 'less not installed')
    def test_less(self):
        self.sh.sendline('cat filename | less')
        self.sh.expect_exact([':', '(END)'])
        self.sh.send('q')
        self.sh.expect_exact(PROMPT)
        self.pipeline()

    def test_background(self):
        for i, command in enumerate(('sleep 300&', 'sleep 299 &'), 1):
            self.assertIn(f'[{i}]', self.cmd(command))
        self.assertEqual(self.cmd('jobs').count('Running'), 2)
        self.sh.sendline('fg %1')
        self.sh.expect_exact('sleep 300')
        time.sleep(.05)
        self.sh.sendcontrol('c')
        self.sh.expect_exact(PROMPT)
        out = self.cmd('jobs')
        self.assertNotIn('[1]', out)
        self.assertRegex(out, r'\[2\].*Running.*sleep 299')
        self.cmd('kill %2')
        time.sleep(.05)
        self.assertEqual(self.cmd('jobs'), '')

    def test_pipeline_job(self):
        self.sh.sendline('sleep 300 | cat')
        time.sleep(.1)
        self.sh.sendcontrol('z')
        self.sh.expect_exact(PROMPT)
        self.assertIn('Stopped', self.cmd('jobs'))
        self.cmd('bg 1')
        self.assertIn('Running', self.cmd('jobs'))
        self.sh.sendline('fg 1')
        self.sh.expect_exact('sleep 300')
        time.sleep(.05)
        self.sh.sendcontrol('c')
        self.sh.expect_exact(PROMPT)
        self.assertEqual(self.cmd('jobs'), '')

    def test_tokens(self):
        self.assertEqual(self.cmd('echo "a|b" \'&\' x\\&'), 'a|b & x&\n')
        self.assertEqual(self.cmd('echo hi|cat|cat'), 'hi\n')
        for invalid in ('|cat', 'cat||cat', 'echo "abc', 'echo & tail'):
            self.assertIn('Syntax error', self.cmd(invalid))
        self.cmd('cd /tmp')
        self.assertEqual(self.cmd('pwd'), '/tmp\n')

    def test_early_pipe_close(self):
        self.assertEqual(self.cmd('yes | head -n 1'), 'y\n')
        self.assertEqual(self.cmd('seq 100000 | wc -l').strip(), '100000')

    def test_noninteractive(self):
        result = subprocess.run([SHELL], input='true &\n' * 80 + 'sleep .2\njobs\nexit\n',
                                text=True, capture_output=True, timeout=5, check=True)
        self.assertNotIn('Running', result.stdout)
        self.assertFalse(result.stderr)
