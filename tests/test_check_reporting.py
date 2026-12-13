"""Failure details must be visible before a long test run finishes."""
import io
import unittest

from scripts.run_checks import RecordedResult


class TestCheckReporting(unittest.TestCase):
    def test_failure_details_are_streamed_before_the_next_case(self):
        for kind in ("failure", "error", "subtest"):
            with self.subTest(kind=kind):
                output = io.StringIO()
                detail = "early diagnostic for " + kind

                class First(unittest.TestCase):
                    def runTest(self):
                        if kind == "error":
                            raise RuntimeError(detail)
                        if kind == "subtest":
                            with self.subTest(stage="first"):
                                self.fail(detail)
                        else:
                            self.fail(detail)

                class Next(unittest.TestCase):
                    def runTest(self):
                        self.assertIn(detail, output.getvalue())

                result = unittest.TextTestRunner(
                    stream=output, verbosity=2, resultclass=RecordedResult,
                ).run(unittest.TestSuite([First(), Next()]))
                self.assertEqual(len(result.failures) + len(result.errors), 1)
                self.assertEqual(result.testsRun, 2)
