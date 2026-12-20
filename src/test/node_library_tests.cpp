// Copyright (c) 2026 The Custom BCHN authors
// Distributed under the MIT software license.

#include <interfaces/node.h>

#include <test/setup_common.h>

#include <boost/test/unit_test.hpp>

#include <string>

BOOST_FIXTURE_TEST_SUITE(node_library_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(registry_and_factory) {
    const auto backends = interfaces::ListNodeLibraryBackends();
    BOOST_REQUIRE_EQUAL(backends.size(), 2U);

    BOOST_CHECK(backends[0].id == interfaces::NodeLibrary::BCHN);
    BOOST_CHECK_EQUAL(std::string(backends[0].key), "bchn");
    BOOST_CHECK(backends[0].isAvailable());
    BOOST_CHECK(backends[0].create != nullptr);

    BOOST_CHECK(backends[1].id == interfaces::NodeLibrary::Knuth);
    BOOST_CHECK_EQUAL(std::string(backends[1].key), "knuth");
    BOOST_CHECK(!backends[1].isAvailable());
    BOOST_CHECK(backends[1].create == nullptr);

    const auto *bchn = interfaces::FindNodeLibraryBackend("bchn");
    BOOST_REQUIRE(bchn != nullptr);
    BOOST_CHECK(bchn->id == interfaces::NodeLibrary::BCHN);
    BOOST_CHECK(bchn->isAvailable());

    const auto *knuth = interfaces::FindNodeLibraryBackend("knuth");
    BOOST_REQUIRE(knuth != nullptr);
    BOOST_CHECK(knuth->id == interfaces::NodeLibrary::Knuth);
    BOOST_CHECK(!knuth->isAvailable());

    BOOST_CHECK(interfaces::FindNodeLibraryBackend("unknown") == nullptr);
    BOOST_CHECK(interfaces::FindNodeLibraryBackend("") == nullptr);

    BOOST_CHECK(interfaces::IsNodeLibraryAvailable("bchn"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable("knuth"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable("unknown"));
    BOOST_CHECK(!interfaces::IsNodeLibraryAvailable(""));

    BOOST_CHECK(interfaces::MakeNodeLibrary("bchn") != nullptr);
    BOOST_CHECK(interfaces::MakeNode() != nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("knuth") == nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("unknown") == nullptr);
    BOOST_CHECK(interfaces::MakeNodeLibrary("") == nullptr);
}

BOOST_AUTO_TEST_SUITE_END()
