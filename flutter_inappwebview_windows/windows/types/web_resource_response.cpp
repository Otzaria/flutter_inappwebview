#include "../utils/flutter.h"
#include "../utils/strconv.h"
#include "web_resource_response.h"

#include "../utils/log.h"
#include <Shlwapi.h>
#include <limits>
#include <utility>

namespace flutter_inappwebview_plugin
{
  WebResourceResponse::WebResourceResponse(const std::optional<std::string>& contentType,
    const std::optional<std::string>& contentEncoding,
    const std::optional<int64_t>& statusCode,
    const std::optional<std::string>& reasonPhrase,
    const std::optional<std::map<std::string, std::string>>& headers,
    std::optional<std::vector<uint8_t>> data)
    : contentType(contentType), contentEncoding(contentEncoding), statusCode(statusCode),
    reasonPhrase(reasonPhrase), headers(headers), data(std::move(data))
  {}

  WebResourceResponse::WebResourceResponse(const flutter::EncodableMap& map)
    : WebResourceResponse(get_optional_fl_map_value<std::string>(map, "contentType"),
      get_optional_fl_map_value<std::string>(map, "contentEncoding"),
      get_optional_fl_map_value<int64_t>(map, "statusCode"),
      get_optional_fl_map_value<std::string>(map, "reasonPhrase"),
      get_optional_fl_map_value<std::map<std::string, std::string>>(map, "headers"),
      get_optional_fl_map_value<std::vector<uint8_t>>(map, "data"))
  {}

  flutter::EncodableMap WebResourceResponse::toEncodableMap() const
  {
    return flutter::EncodableMap{
    {"contentEncoding", make_fl_value(contentEncoding)},
    {"contentType", make_fl_value(contentType)},
    {"statusCode", make_fl_value(statusCode)},
    {"reasonPhrase", make_fl_value(reasonPhrase)},
    {"headers", make_fl_value(headers)},
    {"data", make_fl_value(data)}
    };
  }

  wil::com_ptr<ICoreWebView2WebResourceResponse> WebResourceResponse::toWebView2Response(const wil::com_ptr<ICoreWebView2Environment> webViewEnvironment) const
  {
    wil::com_ptr<ICoreWebView2WebResourceResponse> webResourceResponse;

    if (webViewEnvironment) {
      wil::com_ptr<IStream> postDataStream = nullptr;
      if (data.has_value()) {
        postDataStream.attach(SHCreateMemStream(data->data(), static_cast<UINT>(data->size())));
        if (!postDataStream) {
          // Out of memory: no response, rather than a successful empty one.
          return nullptr;
        }
      }

      const auto rawStatusCode = statusCode.value_or(200);
      const auto createResponseResult = webViewEnvironment->CreateWebResourceResponse(
        postDataStream.get(),
        rawStatusCode >= static_cast<int64_t>(std::numeric_limits<int>::min()) &&
          rawStatusCode <= static_cast<int64_t>(std::numeric_limits<int>::max())
          ? static_cast<int>(rawStatusCode)
          : 200, // Default to 200 if statusCode is not set or out of range
        reasonPhrase.has_value() ? utf8_to_wide(reasonPhrase.value()).c_str() : L"OK", // Default to "OK" if reasonPhrase is not set
        nullptr,
        &webResourceResponse);

      if (FAILED(createResponseResult) || !webResourceResponse) {
        failedLog(createResponseResult);
        return nullptr;
      }

      wil::com_ptr<ICoreWebView2HttpResponseHeaders> responseHeaders;
      if (SUCCEEDED(webResourceResponse->get_Headers(&responseHeaders))) {
        // Set the headers
        if (headers.has_value()) {
          for (auto const& [key, val] : headers.value()) {
            responseHeaders->AppendHeader(utf8_to_wide(key).c_str(), utf8_to_wide(val).c_str());
          }
        }
        if (contentType.has_value() && !contentType.value().empty()) {
          responseHeaders->AppendHeader(L"Content-Type", utf8_to_wide(contentType.value()).c_str());
        }
        if (contentEncoding.has_value() && !contentEncoding.value().empty()) {
          responseHeaders->AppendHeader(L"Content-Encoding", utf8_to_wide(contentEncoding.value()).c_str());
        }
      }
    }

    return webResourceResponse;
  }
}
