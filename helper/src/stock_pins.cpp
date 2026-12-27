#include "stock.hpp"
#include "stock_image.hpp"

namespace tv {
const std::string_view stock::ebootSha256 =
    "0ce1b495ac9a113bfdedadd7abce10fc1de2e551e517cc972dd0c451e0760e75";
// Reviewed local build. Never derive this pin from a file supplied at install time.
const std::string_view legacySha256 =
    "7cb9b427ac37e4f2b4484769810611558dd82d23e5ee1de6e9f69f387e475660";
const std::string_view volatileSha256 =
    "b423e8f3babf61a8a3e78cf0ca93324d00ed5e5f058a33056ab8f9b267ce7e33";
const std::string_view agentsSha256 =
    "ef2e96385bdf1a5326b82e6282c1431418b624d7d5f5a3e4d470d840bf84dc06";
const std::string_view directSha256 =
    "ad9a8fa5020bdd81e1397921971c199a22834f08c7947b5d650440f7ba3fa5cb";
const std::string_view previousSha256 =
    "e866bc83737dc6e8dbba9483095b32da810b7f181562c3e8fbfdce78ede21b66";
const ImagePin earlierOma[] = {
    {638960, "5dd0b7354ed316c0edac91bcd0e0591ba8b311d385ce06eba34433678e3cf348"},
    {639152, "a07f3b0115a8d7a9b1dc38b60ab91a9dd5f685f2248859952af8628a3e63a5b9"},
    {638736, "2b17981d7109acaebef6ff8517cdb1b063156fea56ef4f0dd4027d1c3baa2551"},
    {638704, "281a3eb0c6367b8768d31ad7db2d3527452d3a4107ba257f8e407ec16ffd71b5"},
    {643728, "3368f85709b938d17ccce6ca04117e03281790ff6018f9a6a4c5f5709638e99b"},
    {646128, "3aa010837ac2d1620295a79d6db8a5059db016beaad1b1e6f1f32ffc1bb1c22f"},
};
const std::string_view omaSha256 =
    "e6a7be5289674969aa9f839f588c7b05fc0b9d1fc139d970acb79633339a95c3";
const std::string_view durableSha256 =
    "1d6f3f74092511d9bfeddbc36651260213671fae99e96ae963f7a7add784a231";
const std::string_view fixedSha256 =
    "ea29a0bf5b516bf09d4a05876295bc8cd267fbe0a34e3678e6ecf1420bd95a99";
const std::string_view polishSha256 =
    "906fb3a849f2d7821a877045fb4c2a3eb28bb138dcb46b14bd931d28acec485f";
const std::string_view modesPatchSha256 =
    "8dbe7b05acc32464a8652a1a702e541ada83f9191461a74cb53e039833a6c836";
const std::string_view modesSha256 =
    "6d4a4037ef3b5938775ad8af5365b470283bdfe4093c5565a4f2405d14f00a71";
const std::string_view factsSha256 =
    "996e391a13aa620b776e174e634298c349112d2f12cf2eaf9ffdbe43f3a6449b";
const std::string_view flowSha256 =
    "c4a21a9baa9d6098c12d3b6b3b670dcd4f6df4f4712c59903603727c6ad92ee2";
const std::string_view adaptiveSha256 =
    "6ff3857dac5c5c94ee9d65b26d05acdac0ea31b210d59b8c1cc5aa024c1cefa7";
const std::string_view tabsSha256 =
    "7acf03ed3f6bbd720f40c489f91c653a19316c01792fdcb841c2455f88376296";
const std::string_view sessionSha256 =
    "1bc0a4c9313e5f9066e48d9e7786020e7b9e11208d6c11afd9a26cb01bb1a7f8";
const std::string_view feedbackSha256 =
    "d81a2bad82720c5844f0e31a35f7289f0efec075833b3f35deb862032c70dc6d";
const std::string_view urgentSha256 =
    "7491f4500dd52bb1f934477bb1212b7993d080e7d481fd70300763d99d4761ec";
const std::string_view unifiedSha256 =
    "e6ef0db56df81c076c6de77f1c1410f398c783197ac97d46c121fa1992e5be1b";
const std::string_view followSha256 =
    "86e210c050eaed36c0855a0990a1e7b338bec6cb04d2a65a3fa0181d1b57ed35";
const std::string_view viewsSha256 =
    "f82bc40d32c9ffe945a4243a32ffe606e93d0e23373f1887d0f35cd49b6d962c";
const std::string_view remoteSha256 =
    "fb80e90dc60722aa12bf23ad153dd245bf809a50f61002f1904fcdca0e81c3ff";
const std::string_view nativeSha256 =
    "0d4c55a65eef6b26965e276c4e804946c7a6a1493d0968a15b25ec1784bd4713";
const std::string_view savedSha256 =
    "d08e276ddd0fccfd00d1f31014795324987ed0a11fc81c499332dee25ddb53a6";
const stock::Pins stock::pins = {
    "49d65cba07fd8213b81c78672486b2e9a2175cfc627b162f726de3758179ca08",
    {{{Firmware::Stock, "1.0.50", appSize,
       "51a7899b41797699fb2ae536113c03b50ed773cb8f4e5905e36c5f69d9548b48",
       "f862a217cb9f507dafb320337b6f333e72510ef268b1743cc6e8e6b58543844f",
       "f19dd0737c96f17e6fd8d980fbbf98146a38fedae543d95fae3d29235faf7fe8"},
      {Firmware::Stock58, "1.0.58", 492736,
       "4faca6fadb330c19b6c1386255b109bd9fe79546ca85ecd41205a6e7fb39f229",
       "4e01e40ee8b3ebcfb5421a7f6dad963603a851b48876cee6218811433d85ce62",
       "1472634c1304e61771047ce46e43fb251e4d9b329bdf7ef8c91d751918d7906d"}}}
};
} // namespace tv
