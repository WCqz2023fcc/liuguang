#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "ai/ai_models.h"

using namespace ft::ai;

TEST(AiModels, EmptyBaseUrlResolvesToDeepSeekDefault) {
  EXPECT_EQ(effective_base_url(""), std::string(kDefaultBaseUrl));
  EXPECT_EQ(effective_base_url("   "), std::string(kDefaultBaseUrl));
  EXPECT_EQ(effective_base_url("https://api.example.com/v1/"),
            "https://api.example.com/v1");
  EXPECT_EQ(effective_base_url(" https://api.example.com/v1// "),
            "https://api.example.com/v1");
}

TEST(AiModels, EndpointUsesBaseUrlAndDefault) {
  EXPECT_EQ(models_endpoint(""), "https://api.deepseek.com/v1/models");
  EXPECT_EQ(models_endpoint("https://api.example.com/v1/"),
            "https://api.example.com/v1/models");
  EXPECT_EQ(models_endpoint("http://127.0.0.1:18080/v1"),
            "http://127.0.0.1:18080/v1/models");
}

TEST(AiModels, ParsesStandardOpenAiModelListAndSortsIt) {
  const ModelListResult result = parse_model_list(R"({
    "object": "list",
    "data": [
      {"id": "deepseek-reasoner", "object": "model"},
      {"id": "deepseek-chat", "object": "model"},
      {"id": "deepseek-reasoner", "object": "model"}
    ]
  })");
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.models, (std::vector<std::string>{"deepseek-chat", "deepseek-reasoner"}));
}

TEST(AiModels, AcceptsStringEntriesSimpleModelsAndSingleModel) {
  const ModelListResult simple = parse_model_list(
      R"({"models":["zeta","alpha","alpha"]})");
  ASSERT_TRUE(simple.ok) << simple.error;
  EXPECT_EQ(simple.models, (std::vector<std::string>{"alpha", "zeta"}));

  const ModelListResult strings = parse_model_list(R"({"data":["mock-model"]})");
  ASSERT_TRUE(strings.ok) << strings.error;
  EXPECT_EQ(strings.models, (std::vector<std::string>{"mock-model"}));
}

TEST(AiModels, RejectsMalformedEmptyAndMissingData) {
  EXPECT_FALSE(parse_model_list("not json").ok);
  EXPECT_FALSE(parse_model_list(R"({"data":[]})").ok);
  EXPECT_FALSE(parse_model_list(R"({"object":"list"})").ok);
  EXPECT_FALSE(parse_model_list(R"({"data":{}})").ok);
  EXPECT_FALSE(parse_model_list(R"({"data":[{"name":"missing-id"}]})").ok);
}

TEST(AiModels, HttpErrorsKeepStatusCodeAndConciseServerMessage) {
  const std::string unauthorized = model_list_http_error(
      401, R"({"error":{"message":"invalid api key","type":"authentication_error"}})");
  EXPECT_NE(unauthorized.find("HTTP 401"), std::string::npos);
  EXPECT_NE(unauthorized.find("invalid api key"), std::string::npos);
  EXPECT_EQ(unauthorized.find('\n'), std::string::npos);

  const std::string empty = model_list_http_error(500, "not json");
  EXPECT_EQ(empty, "获取模型列表失败（HTTP 500）");
}
