# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# See Documentation/contributing/Testing.rst

from copy import copy

from lit.formats import ShTest


class ClothShTest(ShTest):
    def __init__(self, bootstrap_timeout):
        super().__init__(execute_external=False)
        self.bootstrap_timeout = bootstrap_timeout

    def execute(self, test, litConfig):
        # lit times the compiler rebuild and all parity checks as one script.
        if test.path_in_suite == ("Compiler", "Driver", "bootstrap-lexer.test"):
            # The worker reuses its configuration for subsequent fixtures.
            litConfig = copy(litConfig)
            litConfig.maxIndividualTestTime = self.bootstrap_timeout
        return super().execute(test, litConfig)
