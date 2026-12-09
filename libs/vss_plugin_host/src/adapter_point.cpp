//
// Copyright (c) 2026 Virtual Serial Studio contributors
//
// SPDX-License-Identifier: GPL-3.0-or-later
//

#include <vss/plugin/host/adapter_point.hpp>

#include <vss/plugin/api_adapter.hpp>
#include <vss/plugin/protocol.hpp>

#include <memory>
#include <string>
#include <utility>

namespace vss::plugin::host
{

namespace
{

class adapter_point final : public extension_handler
{
public:
    explicit adapter_point(extension_context context)
        : context_(std::move(context))
    {
    }

    bool take(const api_message& message) override
    {
        if (message.op != adapter_state_message::op())
            return false;
        const auto said = decode_as<adapter_state_message>(message);
        if (!said)
        {
            if (message.id != 0)
                context_.link.answer(
                    message.id,
                    error_answer(api_errc::bad_request,
                                 "the adapter state was not written as it "
                                 "must be"));
            return true;
        }
        // A notification is never answered; a request that got here with a
        // good body is not one the plugin may make.
        if (message.id != 0)
        {
            context_.link.answer(
                message.id,
                error_answer(api_errc::bad_request,
                             "the adapter state is a notification"));
            return true;
        }
        if (context_.adapter_reported)
        {
            adapter_report report;
            report.listening = said->listening;
            report.address = said->listening ? said->address : std::string{};
            report.protocol = said->protocol;
            context_.adapter_reported(std::move(report));
        }
        return true;
    }

private:
    extension_context context_;
};

} // namespace

std::unique_ptr<extension_handler>
make_adapter_point(const extension_context& context)
{
    return std::make_unique<adapter_point>(context);
}

} // namespace vss::plugin::host
