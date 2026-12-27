#include "stock.hpp"
#include "stock_image.hpp"

namespace tv {
const std::string_view stock::ebootSha256 =
    "c8f5d0341d54d951a71b136e6e2afcb14d11ed8489a7ae126a8fee0df6ecf193";
// Same synthetic first sector as stock, followed by a bounded header and 'X' bytes.
const std::string_view volatileSha256 =
    "55697334c35b1e5924c2aacae4198d9ed04a80711eec95420c7d3cbb40e28bdd";
const std::string_view agentsSha256 =
    "d19aee1a8d2281cfd0cacd5e7d71f61c6f8109573a86cfd8f9504615faafc928";
const std::string_view directSha256 =
    "c6515fd443b90befb9a3b0e32363becb7b6e4c53ed8df6cafbb0b6a2d4c8602a";
const std::string_view previousSha256 =
    "e45c5de0a80a83037efb6594aa4af38d582ce299d446847ec33fadcc45664da4";
const ImagePin earlierOma[] = {
    {638960, "e533674d7d11842a9d72d2ae53b71009cb622a61f66b73e1a766d063f2d80745"},
    {639152, "fe7660b140c5ecbadb8241bbc15978728224a6c3ab39c6f5beb818785807aa01"},
    {638736, "92886de95f95428a0b3e10f17bd6478c2bc762e1483de3470ab91abe265be957"},
    {638704, "8f1f74f2e5a385add256ca2304248705e125be51f02c2acc8f18b6f5c5ec5cd3"},
    {643728, "3b4e2163c4c3b65cad32a581a8ea180a689b488314d2a1ef8cf3c5a51e95148e"},
    {646128, "4d066ec31de8d946562195479b747ce9b72473995056538a00ec7288ad1dbff2"},
};
const std::string_view omaSha256 =
    "64320dbf1a2592f99d6f6b2a70a7a7f965a15d296986efad6171a96f8bea47d4";
const std::string_view durableSha256 =
    "302a0db3ea0112115154e44cac18b8a0e879a42c75916fe82b770ee554ab0082";
// Distinguish previous images even when they have the same size as the current one.
const std::string_view fixedSha256 =
    "e7f7522d072762878774e2b532d994d8bd036d3c7de8cb365f8db50e64e2b57a";
const std::string_view polishSha256 =
    "12e782ae73a76a6255a8aaa3d68c7468505b73af300df3b893be68a4f1ce9344";
const std::string_view modesPatchSha256 =
    "db69d077cc1f2e82cf6aa5c0b2638848a2787fb76475e7b0a8e02cecdd3a1236";
const std::string_view modesSha256 =
    "4ef16d834f5c4f865d56078e37eb52c2f63ed633250868c8f71e6fb963c1c46b";
const std::string_view factsSha256 =
    "094879389f2864cec918ce8fc1879c07fe65f59c4649d9d6770f6ccd4600ff72";
const std::string_view flowSha256 =
    "fbb767e60cb2cb70c88724f6aad76425b1036d6e7a2a2a95b46044a5ace694b1";
const std::string_view adaptiveSha256 =
    "90c634aa3d5f27b726923aabef47d7a9d1a083af84c34dc7165c77841edd7343";
const std::string_view tabsSha256 =
    "e26ee2e78bab20ddc42bd0347234efb5ad74f0c702d193cdaef85c1c9500f6bd";
const std::string_view sessionSha256 =
    "93ce94da6b6052bc638da06c0aef9dedc27772f4d64ee399f69b6d54b52ac70d";
const std::string_view feedbackSha256 =
    "5d01bfc625d2a542434e05771f65a8572ae1aeb3bff33b91237e1f5f28b47eb6";
const std::string_view urgentSha256 =
    "73f98f7c1d58b7fe517568c2a7adba739a5dd0eba6d1c07cd21f7d3638a229f9";
const std::string_view unifiedSha256 =
    "8759a3b1471cc566780f7f2036d3e6de10739b231467c7c7edabd3774e6f21c0";
const std::string_view followSha256 =
    "639783dc9c4cba4b03cb93d2d384f8c3cc8b0660a90c13cbdc766e838023cee8";
const std::string_view viewsSha256 =
    "0a9246888921b051497dd70b87af1fe94dc60e5673e8e0589343d3827fb9219a";
const std::string_view remoteSha256 =
    "5e8a58d9921584a63fa20118d7db116bcdb9dc90ad27143751c53cb8dc7c19e0";
const std::string_view nativeSha256 =
    "b54c80b5d0bb8f7920dfa0d39b53406d96abc696a87fa9f7ceeaf90a79f018a3";
const std::string_view savedSha256 =
    "064dd76234fd520f0dffe20b0df031695354bfab09658f6b1458b26364bd7c04";
const std::string_view legacySha256 =
    "72483b8c92ed15ef64edf66a28b43783d36c82ec0bd23f7a88ade3b065e8bbc9";
// Repeating bytes 00..ff. No physical transport is linked into this executable.
const stock::Pins stock::pins = {
    "aec34a41b3c5251b6222c2dad8016d44cdf3ed7a1b19f1f8a3b5343859bdb46f",
    {{{Firmware::Stock, "1.0.50", appSize,
       "52f418abf0fe2192f4276acc9c37d01de8ba8749f1464f730e7f470a153af0bb",
       "af148b9c3c3df32319f44446f0add20f47cb00a282476ab0e1a6c62a2dc86c9e",
       "d7a9a695d72773becb473c807037619773cedc1fd85e98ed17754b0fd478b95f"},
      {Firmware::Stock58, "1.0.58", 492736,
       "194a5abb6bd9c54d7d472e926aab1fcfaa6bd42ce4e599f106ba74661c197617",
       "458c42b3e897d46283cbde390e15d5edd040c70cf81538e67afc50c3f09db0fc",
       "21824ee262ef720bd04069ab58853461c27b575b6fdec3e707f0e3b722ec9813"}}}
};
} // namespace tv
