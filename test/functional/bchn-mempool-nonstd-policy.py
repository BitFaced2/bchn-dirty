#!/usr/bin/env python3
# Copyright (c) 2026 The Bitcoin developers
# Distributed under the MIT software license, see the accompanying
# file COPYING or http://www.opensource.org/licenses/mit-license.php.
"""
Test the run-time standardness policy: the command-line options, the
per-network defaults, the keys reported by getmempoolinfo, the relay
boundaries and how peers that send non-standard transactions are treated.
"""

from decimal import Decimal

from test_framework.address import script_to_p2sh
from test_framework.messages import (
    COIN,
    CBlock,
    COutPoint,
    CTransaction,
    CTxIn,
    CTxOut,
    FromHex,
    ToHex,
    msg_tx,
    ser_compact_size,
)
from test_framework.p2p import P2PInterface
from test_framework.script import (
    CScript,
    OP_DROP,
    OP_EQUAL,
    OP_HASH160,
    OP_RETURN,
    OP_TRUE,
    hash160,
)
from test_framework.test_framework import BitcoinTestFramework
from test_framework.util import assert_equal, connect_nodes, wait_until

FUNDING_BLOCKS = 110
REDEEM_SCRIPT = CScript([OP_TRUE])
P2SH_SCRIPT = CScript([OP_HASH160, hash160(REDEEM_SCRIPT), OP_EQUAL])
SCRIPT_SIG = CScript([REDEEM_SCRIPT])
# Serialized sizes: input = 36 outpoint + 1 length + 2 scriptSig + 4 sequence,
# P2SH output = 8 value + 1 length + 23 script
INPUT_SIZE = 43
P2SH_OUTPUT_SIZE = 32
P2SH_OUTPUT_SAT = 1000
# A script over 201 bytes that matches no template: non-standard whether or
# not Upgrade 12 (pay-to-script up to 201 bytes) is active.
NONSTD_SCRIPT = CScript([b'\x00' * 200, OP_DROP, OP_TRUE])
NONSTD_OUTPUT_SAT = 2000
SIZE_ERROR = 'Error: -maxstandardtxsize must be between 100000 and 1000000'


def p2sh_output(value=P2SH_OUTPUT_SAT):
    return CTxOut(nValue=value, scriptPubKey=P2SH_SCRIPT)


# Standard OP_RETURN script sizes (up to the 223-byte default limit) that
# op_return_output() can build.
OP_RETURN_SIZES = set(range(3, 78)) | set(range(79, 224))


def op_return_output(script_size):
    """OP_RETURN output whose script is exactly script_size bytes (3..258,
    except 78, which no single push can produce)."""
    if 3 <= script_size <= 77:
        script = CScript([OP_RETURN, b'\x00' * (script_size - 2)])
    elif 79 <= script_size <= 258:
        script = CScript([OP_RETURN, b'\x00' * (script_size - 3)])
    else:
        raise ValueError(script_size)
    assert_equal(len(script), script_size)
    return CTxOut(nValue=0, scriptPubKey=script)


def make_tx(utxo, extra_outputs, fee, n_p2sh=1):
    """Spend a P2SH(OP_TRUE) utxo into n_p2sh P2SH outputs (the first one
    takes the change) followed by extra_outputs."""
    tx = CTransaction()
    tx.vin = [CTxIn(COutPoint(int(utxo['txid'], 16), utxo['vout']),
                    SCRIPT_SIG)]
    spent = (P2SH_OUTPUT_SAT * (n_p2sh - 1)
             + sum(out.nValue for out in extra_outputs))
    tx.vout = ([p2sh_output(utxo['value'] - fee - spent)]
               + [p2sh_output() for _ in range(n_p2sh - 1)]
               + list(extra_outputs))
    tx.rehash()
    return tx


def make_tx_of_size(node, utxo, size):
    """Return a transaction that serializes to exactly size bytes, with a
    fee of at least size satoshis (1 sat/byte). It is made of P2SH(OP_TRUE)
    outputs of 1,000 sat plus, if needed, one OP_RETURN of 0 to 220 data
    bytes. node is unused; it is kept for the shared helper interface."""
    # An OP_RETURN output costs 9 + script bytes; op_return_output() can
    # build scripts of 3..77 and 79..223 bytes. Walk the P2SH count down from
    # the estimate until the remainder is 0 or a buildable OP_RETURN.
    estimate = size // P2SH_OUTPUT_SIZE
    for n_p2sh in range(estimate, max(estimate - 40, 0), -1):
        for has_return in (False, True):
            n_out = n_p2sh + (1 if has_return else 0)
            rest = (size - 4 - 1 - INPUT_SIZE - len(ser_compact_size(n_out))
                    - 4 - P2SH_OUTPUT_SIZE * n_p2sh)
            if not has_return and rest == 0:
                extra = []
            elif has_return and rest - 9 in OP_RETURN_SIZES:
                extra = [op_return_output(rest - 9)]
            else:
                continue
            tx = make_tx(utxo, extra, size, n_p2sh)
            assert_equal(len(tx.serialize()), size)
            return tx
    raise ValueError("cannot build a transaction of {} bytes".format(size))


def verdict(node, tx):
    """(allowed, reject-reason) from testmempoolaccept."""
    res = node.testmempoolaccept([ToHex(tx)])[0]
    return res['allowed'], res.get('reject-reason')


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

    def fund(self):
        """Mine P2SH(OP_TRUE) coinbases on node0 and give node1 the chain."""
        self.log.info("Reconnect the nodes and mine spendable coinbases")
        if not self.nodes[0].getpeerinfo():
            connect_nodes(self.nodes[0], self.nodes[1])
        self.generatetoaddress(self.nodes[0], FUNDING_BLOCKS,
                               script_to_p2sh(REDEEM_SCRIPT))
        self.sync_blocks()
        self.utxos = []
        for height in range(1, 13):
            block = FromHex(CBlock(), self.nodes[0].getblock(
                self.nodes[0].getblockhash(height), 0))
            coinbase = block.vtx[0]
            coinbase.rehash()
            assert_equal(coinbase.vout[0].scriptPubKey, P2SH_SCRIPT)
            self.utxos.append({'txid': coinbase.hash, 'vout': 0,
                               'value': coinbase.vout[0].nValue})

    def check(self, node, tx, allowed, reason=None):
        got = verdict(node, tx)
        assert_equal(got, (allowed, reason))

    def test_size_boundaries(self):
        self.log.info("Transaction size limits: 1,000,000 (node0) and 100,000 (node1)")
        utxo = self.utxos[0]
        node0, node1 = self.nodes
        tx = make_tx_of_size(node0, utxo, 1000000)
        self.check(node0, tx, True)
        # Consensus caps the size before policy is looked at, so this one is
        # refused as a consensus failure, not as a policy failure.
        tx = make_tx_of_size(node0, utxo, 1000001)
        self.check(node0, tx, False, '16: bad-txns-oversize')

        tx = make_tx_of_size(node1, utxo, 100000)
        self.check(node1, tx, True)
        tx = make_tx_of_size(node1, utxo, 100001)
        self.check(node1, tx, False, '64: tx-size')
        # The friendly node still accepts what the default node refuses
        self.check(node0, tx, True)

        self.log.info("A size that is neither preset value applies as set")
        at_limit = make_tx_of_size(node1, utxo, 300000)
        over_limit = make_tx_of_size(node1, utxo, 300001)
        for extra in ([], ['-permitnonstdscripts=1']):
            self.restart_node(1, ['-maxstandardtxsize=300000'] + extra)
            self.check(node1, at_limit, True)
            self.check(node1, over_limit, False, '64: tx-size')
        self.restart_node(1)
        connect_nodes(node0, node1)

    def test_nonstandard_script(self):
        self.log.info("Non-standard output script: accepted by node0 only")
        tx = make_tx(self.utxos[1], [CTxOut(NONSTD_OUTPUT_SAT, NONSTD_SCRIPT)],
                     10000)
        self.check(self.nodes[0], tx, True)
        self.check(self.nodes[1], tx, False, '64: scriptpubkey')

    def test_unchanged_rules(self):
        self.log.info("Version, OP_RETURN size and dust rules are the same on both nodes")
        for node in self.nodes:
            tx = make_tx(self.utxos[2], [], 10000)
            tx.nVersion = 3
            self.check(node, tx, False, '64: version')

            self.check(node, make_tx(self.utxos[2], [op_return_output(223)],
                                     10000), True)
            self.check(node, make_tx(self.utxos[2], [op_return_output(224)],
                                     10000), False, '64: oversize-op-return')

            self.check(node, make_tx(self.utxos[2], [p2sh_output(540)],
                                     10000), True)
            self.check(node, make_tx(self.utxos[2], [p2sh_output(539)],
                                     10000), False, '64: dust')

    def peer_info(self, node, subver_part):
        peers = [p for p in node.getpeerinfo() if subver_part in p['subver']]
        assert_equal(len(peers), 1)
        return peers[0]

    def test_nonstandard_peer_not_punished(self):
        self.log.info("A non-standard transaction from a peer is not punished")
        node0, node1 = self.nodes
        nonstd_a = make_tx(self.utxos[3], [CTxOut(NONSTD_OUTPUT_SAT, NONSTD_SCRIPT)],
                           10000)
        nonstd_b = make_tx(self.utxos[4], [CTxOut(NONSTD_OUTPUT_SAT, NONSTD_SCRIPT)],
                           10000)
        standard = make_tx(self.utxos[5], [], 10000)

        peer = node1.add_p2p_connection(P2PInterface())
        peer.send_message(msg_tx(nonstd_a))
        peer.sync_with_ping()
        assert peer.is_connected
        assert nonstd_a.hash not in node1.getrawmempool()
        info = self.peer_info(node1, 'python-p2p')
        assert_equal(info['banscore'], 0)
        peer.peer_disconnect()
        peer.wait_for_disconnect()

        self.log.info("A node relaying it does not get punished either")
        # node1 receives the non-standard one from node0 and refuses it
        with node1.assert_debug_log(
                ['{} from peer='.format(nonstd_b.hash),
                 'was not accepted: scriptpubkey'], timeout=10):
            node0.sendrawtransaction(ToHex(nonstd_b))
            node0.sendrawtransaction(ToHex(standard))
            # Never sync_mempools here: the non-standard one never arrives
            wait_until(lambda: standard.hash in node1.getrawmempool())
        assert nonstd_b.hash not in node1.getrawmempool()
        assert_equal(self.peer_info(node1, 'testnode-0')['banscore'], 0)
        assert_equal(self.peer_info(node0, 'testnode-1')['banscore'], 0)

    def test_big_orphan_ignored(self):
        self.log.info("Orphans over 100,000 bytes are ignored and their sender is not scored")
        node0 = self.nodes[0]
        peer = node0.add_p2p_connection(P2PInterface())
        # The orphan limit stays at 100,000 bytes on the friendly node too.
        # Each case spends a different unknown parent so the txids differ.
        for parent, size, stored in ((0xdead, 100000, True),
                                     (0xdeae, 100001, False),
                                     (0xdeaf, 200000, False)):
            missing_parent = {'txid': '{:064x}'.format(parent), 'vout': 0,
                              'value': COIN}
            tx = make_tx_of_size(node0, missing_parent, size)
            if stored:
                expected, unexpected = (['stored orphan tx ' + tx.hash],
                                        ['ignoring large orphan tx'])
            else:
                ignored = 'ignoring large orphan tx (size: {}, hash: {})'.format(
                    size, tx.hash)
                expected, unexpected = ([ignored],
                                        ['stored orphan tx ' + tx.hash])
            with node0.assert_debug_log(expected, unexpected):
                peer.send_message(msg_tx(tx))
                peer.sync_with_ping()
            assert peer.is_connected
            assert_equal(self.peer_info(node0, 'python-p2p')['banscore'], 0)
            assert tx.hash not in node0.getrawmempool()
        peer.peer_disconnect()
        peer.wait_for_disconnect()

    def run_test(self):
        self.test_defaults_and_args()
        self.test_init_errors()
        self.test_range_edges_and_overrides()

        self.fund()
        self.test_size_boundaries()
        self.test_nonstandard_script()
        self.test_unchanged_rules()
        self.test_nonstandard_peer_not_punished()
        self.test_big_orphan_ignored()


if __name__ == '__main__':
    NonStandardPolicyTest().main()
