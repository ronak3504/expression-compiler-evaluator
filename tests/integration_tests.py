"""End-to-end tests for the exprc CLI and the web server. Standard library only."""

import http.client
import json
import os
import subprocess
import sys
import threading
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
os.environ["EXPRC"] = EXPRC = str(Path(os.environ.get("EXPRC", ROOT / "exprc")).resolve())
sys.path.insert(0, str(ROOT / "web"))
import server  # noqa: E402


def exprc(*args, stdin=""):
    return subprocess.run([EXPRC, *args], input=stdin, capture_output=True, text=True,
                          encoding="utf-8", timeout=30, check=False)


class CliTests(unittest.TestCase):
    def test_expression_with_variables(self):
        done = exprc("--var", "x=5", "-v", "y=-1.5", "x * y")
        self.assertEqual((done.returncode, done.stdout, done.stderr), (0, "-7.5\n", ""))

    def test_expression_starting_with_minus(self):
        self.assertEqual(exprc("--", "-5 + 3").stdout, "-2\n")
        self.assertEqual(exprc("-5 + 3").returncode, 2)

    def test_exit_codes(self):
        self.assertEqual(exprc("1 +").returncode, 1)
        self.assertEqual(exprc("1 / 0").returncode, 1)
        for args in (["--nope"], ["--var"], ["--var", "x"], ["--var", "let=1", "1"],
                     ["--var", "x=1 +", "1"], ["--runs", "0", "1"], ["1", "2"],
                     ["--batch", "/does/not/exist"], ["--batch", "-", "1"]):
            with self.subTest(args=args):
                self.assertEqual(exprc(*args).returncode, 2)

    def test_dump_and_profile(self):
        out = exprc("--dump", "--profile", "-v", "x=1", "x + 2 * 3").stdout
        for text in ("AST before optimization", "AST after optimization",
                     "Bytecode before optimization", "Bytecode after optimization",
                     "constant-folding: 2 * 3  =>  6", "6 instructions", "4 instructions"):
            self.assertIn(text, out)

    def test_json_schema(self):
        report = json.loads(exprc("--json", "-v", "x=4", "x + 2 * 3").stdout)
        self.assertTrue(report["ok"])
        self.assertEqual(report["result"], {"type": "int", "value": 10, "text": "10"})
        self.assertEqual([t["text"] for t in report["tokens"]], ["x", "+", "2", "*", "3"])
        self.assertEqual(report["ast"]["unoptimized"]["children"][0]["label"], "Binary +")
        self.assertEqual(len(report["bytecode"]["unoptimized"]), 6)
        self.assertEqual([i["op"] for i in report["bytecode"]["optimized"]],
                         ["LOAD", "CONST", "ADD_I", "HALT"])
        self.assertEqual(report["instruction_count"], 4)
        self.assertGreater(report["runtime_ns"], 0)
        self.assertEqual(report["diagnostics"], [])

    def test_json_no_opt_selects_the_unoptimized_run(self):
        report = json.loads(exprc("--json", "--no-opt", "1 + 2").stdout)
        self.assertEqual(report["instruction_count"], 4)
        self.assertEqual(report["profile"]["optimized"]["instruction_count"], 2)

    def test_json_errors(self):
        for source, stage in (("1 $ 2", "lex"), ("1 +", "parse"), ("!1", "type"), ("1/0", "runtime")):
            with self.subTest(source=source):
                done = exprc("--json", source)
                report = json.loads(done.stdout)
                self.assertEqual(done.returncode, 1)
                self.assertIsNone(report["result"])
                self.assertEqual(report["diagnostics"][0]["stage"], stage)

    def test_batch(self):
        done = exprc("--batch", "-", "-v", "x=2", stdin="# comment\n\nx + 1\r\n1 / 0\ntrue")
        self.assertEqual(done.returncode, 1)
        self.assertEqual(done.stdout, "3: x + 1  =>  3\n5: true  =>  true\n")
        self.assertIn("in -, line 4", done.stderr)
        self.assertIn("2 succeeded, 1 failed", done.stderr)

    def test_batch_json_is_one_object_per_line(self):
        lines = exprc("--json", "-b", "-", stdin="1\n1 +\n").stdout.splitlines()
        self.assertEqual([json.loads(line)["ok"] for line in lines], [True, False])

    def test_example_file(self):
        done = exprc("--batch", str(ROOT / "examples" / "demo.expr"), "-v", "x=7")
        self.assertEqual(done.returncode, 0, done.stderr)

    def test_repl(self):
        done = exprc(stdin="x = 4\nlet y = x * 2;\nlet z = 1; z + y\nx == 4\nbad\n"
                           ":unset x\nx\n:vars\n:quit\n99\n")
        self.assertEqual(done.returncode, 0)
        self.assertEqual(done.stdout, "x = 4\ny = 8\n9\ntrue\ny = 8 : int\n")
        self.assertEqual(done.stderr.count("undefined variable"), 2)


class QuietHandler(server.Handler):
    def log_message(self, *args):
        pass


class WebTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.httpd = server.ThreadingHTTPServer(("127.0.0.1", 0), QuietHandler)
        cls.thread = threading.Thread(target=cls.httpd.serve_forever)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.thread.join()
        cls.httpd.server_close()

    def request(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.httpd.server_port, timeout=30)
        try:
            connection.request(method, path, body)
            response = connection.getresponse()
            return response.status, response.read()
        finally:
            connection.close()

    def evaluate(self, payload):
        status, body = self.request("POST", "/api/evaluate", json.dumps(payload))
        return status, json.loads(body)

    def test_serves_only_the_page(self):
        status, body = self.request("GET", "/")
        self.assertEqual(status, 200)
        self.assertIn(b"<title>Expression Compiler</title>", body)
        self.assertEqual(self.request("GET", "/server.py")[0], 404)
        self.assertEqual(self.request("GET", "/../LICENSE")[0], 404)

    def test_evaluates(self):
        status, report = self.evaluate({"expression": "-x + 1", "variables": {"x": "5"}})
        self.assertEqual((status, report["result"]["text"]), (200, "-4"))

    def test_optimize_flag(self):
        _, report = self.evaluate({"expression": "1 + 2", "optimize": False})
        self.assertEqual((report["optimize"], report["instruction_count"]), (False, 4))

    def test_expression_errors_are_reports(self):
        status, report = self.evaluate({"expression": "1 +"})
        self.assertEqual((status, report["ok"]), (200, False))

    def test_input_is_never_treated_as_an_option_or_shell(self):
        for expression in ("--help", "$(id)", "; ls"):
            status, report = self.evaluate({"expression": expression})
            self.assertEqual((status, report["ok"]), (200, False))

    def test_bad_requests(self):
        for payload in ([], {}, {"expression": 1}, {"expression": "1", "variables": {"x": 1}},
                        {"expression": "1", "variables": {"1x": "1"}},
                        {"expression": "1", "variables": {"x": ""}},
                        {"expression": "1", "optimize": "no"}, {"expression": "\0"},
                        {"expression": "\ud800"}):
            with self.subTest(payload=payload):
                status, report = self.evaluate(payload)
                self.assertEqual(status, 400)
                self.assertTrue(report["error"])
        self.assertEqual(self.request("POST", "/api/evaluate", "{")[0], 400)


if __name__ == "__main__":
    unittest.main()
