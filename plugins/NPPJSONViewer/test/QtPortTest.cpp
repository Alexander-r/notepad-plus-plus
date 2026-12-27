// Qt port: what was changed in the code that upstream's tests do not cover

#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "JsonHandler.h"
#include "RapidJsonHandler.h"
#include "TrackingStream.h"

namespace
{
    // Writes down what would be in the tree, one line for each node, and hands out nodes that are only numbers
    class RecordingTree : public TreeHandler
    {
    public:
        std::string lines;

        HTREEITEM InsertToTree(HTREEITEM parent, const std::string& text) override
        {
            const auto number = ++m_count;
            lines += std::to_string(reinterpret_cast<std::uintptr_t>(parent)) + ">" + std::to_string(number) + " " + text + "\n";
            return reinterpret_cast<HTREEITEM>(static_cast<std::uintptr_t>(number));
        }

        HTREEITEM InsertToTree(HTREEITEM parent, const std::string& text, const Position&) override
        {
            return InsertToTree(parent, text);
        }

        void AppendNodeCount(HTREEITEM node, unsigned elementCount, bool) override
        {
            lines += "#" + std::to_string(reinterpret_cast<std::uintptr_t>(node)) + "=" + std::to_string(elementCount) + "\n";
        }

    private:
        int m_count = 100;
    };

    Result Parse(const std::string& text, RecordingTree& tree)
    {
        auto                    pTS = std::make_shared<TrackingStream>(text);
        RapidJsonHandler        handler(&tree, reinterpret_cast<HTREEITEM>(1), pTS);
        rapidjson::StringBuffer sb;
        return JsonHandler({}).ParseJson<flgBaseReader>(text, sb, handler, pTS);
    }
}    // namespace

TEST(QtPortTest, SortKeepsValuesOfRepeatedKey)
{
    auto result = JsonHandler({}).SortJsonByKey(R"({"b":1,"a":2,"b":[3],"a":4})", LE::kLf, LF::kFormatSingleLineArray, ' ', 0);
    ASSERT_TRUE(result);
    auto compressed = JsonHandler({}).GetCompressedJson(*result);
    ASSERT_TRUE(compressed);
    EXPECT_EQ(*compressed, R"({"a":2,"a":4,"b":1,"b":[3]})");
}

TEST(QtPortTest, EmptyKeyIsANode)
{
    RecordingTree tree;
    ASSERT_TRUE(Parse(R"({"":{"x":1},"y":2})", tree));
    EXPECT_EQ(tree.lines, "1>101 \n101>102 x : 1\n#101=1\n1>103 y : 2\n");
}
