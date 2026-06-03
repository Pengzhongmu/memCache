/*
 * Copyright (c) Huawei Technologies Co., Ltd. 2025-2025. All rights reserved.
 * MemCache_Hybrid is licensed under Mulan PSL v2.
 * You can use this software according to the terms and conditions of the Mulan PSL v2.
 * You may obtain a copy of Mulan PSL v2 at:
 *          http://license.coscl.org.cn/MulanPSL2
 * THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND,
 * EITHER EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO NON-INFRINGEMENT,
 * MERCHANTABILITY OR FIT FOR A PARTICULAR PURPOSE.
 * See the Mulan PSL v2 for more details.
 */

#include <gtest/gtest.h>

#include "common/mmc_ip_validator.h"

using namespace ock::mmc;
using namespace testing;

namespace {
constexpr char kIpv4Url[] = "tcp://192.168.1.10:5000";
constexpr char kIpv6Url[] = "tcp://[::1]:5001";
constexpr char kDomainUrl[] = "tcp://example.com:5002";
constexpr char kLocalhostUrl[] = "tcp://localhost:5003";
constexpr char kHttpDomainUrl[] = "http://example.com:8000";
constexpr char kInvalidHostUrl[] = "tcp://-bad-host:5004";
constexpr char kInvalidUrlNoPort[] = "tcp://example.com";
} // namespace

TEST(DomainUrlParserTest, ParseIpv4Url_Success)
{
    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(kIpv4Url));
    EXPECT_EQ(parser.GetPort(), 5000U);
    EXPECT_EQ(parser.GetIp(), "192.168.1.10");
    EXPECT_FALSE(parser.IsIpv6());
}

TEST(DomainUrlParserTest, ParseIpv6Url_Success)
{
    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(kIpv6Url));
    EXPECT_EQ(parser.GetPort(), 5001U);
    EXPECT_EQ(parser.GetIp(), "::1");
    EXPECT_TRUE(parser.IsIpv6());
}

TEST(DomainUrlParserTest, ParseDomainUrl_Success)
{
    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(kDomainUrl));
    EXPECT_EQ(parser.GetPort(), 5002U);
    EXPECT_FALSE(parser.GetIp().empty());
    EXPECT_TRUE(parser.IsInitialized());
}

TEST(DomainUrlParserTest, ParseLocalhostUrl_Success)
{
    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(kLocalhostUrl));
    EXPECT_EQ(parser.GetPort(), 5003U);
    EXPECT_FALSE(parser.GetIp().empty());
    EXPECT_TRUE(parser.IsInitialized());
}

TEST(DomainUrlParserTest, ParseHttpDomainUrl_Success)
{
    UrlParser parser;
    ASSERT_TRUE(parser.Initialize(kHttpDomainUrl));
    EXPECT_EQ(parser.GetPort(), 8000U);
    EXPECT_FALSE(parser.GetIp().empty());
    EXPECT_EQ(parser.GetProtocol(), "http://");
}

TEST(DomainUrlParserTest, ParseInvalidHostUrl_Fail)
{
    UrlParser parser;
    EXPECT_FALSE(parser.Initialize(kInvalidHostUrl));
    EXPECT_FALSE(parser.IsInitialized());
}

TEST(DomainUrlParserTest, ParseUrlWithoutPort_Fail)
{
    UrlParser parser;
    EXPECT_FALSE(parser.Initialize(kInvalidUrlNoPort));
    EXPECT_FALSE(parser.IsInitialized());
}

TEST(DomainUrlParserTest, ParserManagerCreateDomainParser_Success)
{
    auto &mgr = IpAddressParserMgr::getInstance();
    auto parser = mgr.CreateParser(kDomainUrl);
    ASSERT_NE(parser, nullptr);
    EXPECT_TRUE(parser->IsInitialized());
    EXPECT_EQ(parser->GetPort(), 5002U);
}
