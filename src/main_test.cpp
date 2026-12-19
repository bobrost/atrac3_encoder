#include "tests/TestRunner.h"

void addQmfTests(TestRunner&);
void addDctTests(TestRunner&);
void addFftTests(TestRunner&);
void addAtracDecodeTests(TestRunner&);
void addPsychoacousticTests(TestRunner&);
void addEvaluationTests(TestRunner&);

int main() {
  TestRunner runner;
  addQmfTests(runner);
  addDctTests(runner);
  addFftTests(runner);
  addAtracDecodeTests(runner);
  addPsychoacousticTests(runner);
  addEvaluationTests(runner);
  bool ok = runner.runAll();
  return (ok ? 0 : -1);
}
