#!/usr/bin/env python3
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Test the run-time standardness policy: the command-line options, the
per-network defaults and the keys reported by getmempoolinfo.
"""

from decimal import Decimal

from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal

SIZE_ERROR = 'Error: -maxstandardtxsize must be between 100000 and 1000000'


class NonStandardPolicyTest(BitcoinTestFramework):

    def set_test_params(self):
        self.num_nodes = 2
        self.setup_clean_chain = True
        self.extra_args = [
            ['-maxstandardtxsize=1000000', '-permitnonstdscripts=1'],
            [],
        ]

    def test_defaults_and_args(self):
        self.log.info("Policy values reported by getmempoolinfo")
        info = self.nodes[1].getmempoolinfo()
        assert_equal(info['maxstandardtxsize'], 100000)
        assert_equal(info['permitnonstdscripts'], False)
        assert_equal(info['permitbaremultisig'], True)
        assert_equal(info['maxdatacarriersize'], 223)
        assert_equal(info['dustrelayfee'], Decimal('0.00001'))

        info = self.nodes[0].getmempoolinfo()
        assert_equal(info['maxstandardtxsize'], 1000000)
        assert_equal(info['permitnonstdscripts'], True)

    def test_init_errors(self):
        self.log.info("Out-of-range values are refused at startup")
        self.stop_node(1)
        self.nodes[1].assert_start_raises_init_error(
            ['-maxstandardtxsize=99999'], SIZE_ERROR)
        self.nodes[1].assert_start_raises_init_error(
            ['-maxstandardtxsize=1000001'], SIZE_ERROR)
        self.nodes[1].assert_start_raises_init_error(
            ['-dustrelayfee=0'],
            "Error: Invalid amount for -dustrelayfee=<amount>: '0'")

    def test_range_edges_and_overrides(self):
        self.log.info("Accepted range edges")
        node = self.nodes[1]
        for size in (100000, 100001, 999999, 1000000):
            self.start_node(1, ['-maxstandardtxsize={}'.format(size)])
            assert_equal(node.getmempoolinfo()['maxstandardtxsize'], size)
            self.stop_node(1)

        self.log.info("Other options still override the policy defaults")
        self.start_node(1, ['-permitbaremultisig=0', '-datacarriersize=80',
                            '-dustrelayfee=0.00002'])
        info = node.getmempoolinfo()
        assert_equal(info['permitbaremultisig'], False)
        assert_equal(info['maxdatacarriersize'], 80)
        assert_equal(info['dustrelayfee'], Decimal('0.00002'))
        self.stop_node(1)

        # Restore the normal arguments for later cases
        self.start_node(1)

    def run_test(self):
        self.test_defaults_and_args()
        self.test_init_errors()
        self.test_range_edges_and_overrides()
        # Part B (relay behaviour of the policy) is added by a later change.


if __name__ == '__main__':
    NonStandardPolicyTest().main()
