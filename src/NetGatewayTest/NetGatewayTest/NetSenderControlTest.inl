#pragma once

template<class Sender>
auto NetSenderControlTest::invoke(Sender& sender, int32_t action, int selected) ->
    decltype(sender.controlGateway(static_cast<typename NetSenderControlArgument<decltype(&Sender::controlGateway)>::Type>(action)), int32_t())
{
    (void)selected;
    typedef typename NetSenderControlArgument<decltype(&Sender::controlGateway)>::Type Argument;
    if (!std::is_enum<Argument>::value ||
        !std::is_same<decltype(sender.controlGateway(static_cast<Argument>(action))), int32_t>::value)
    {
        return NI_INVALID_STATE;
    }
    return sender.controlGateway(static_cast<Argument>(action));
}

template<class Sender>
int32_t NetSenderControlTest::invoke(Sender& sender, int32_t action, long selected)
{
    (void)sender;
    (void)action;
    (void)selected;
    return NI_NOT_SUPPORTED;
}
    
template<class Sender>
auto NetSenderControlTest::progress(Sender& sender, int selected) -> decltype(sender.pollGatewayControl(), int32_t())
{
    (void)selected;
    return std::is_same<decltype(sender.pollGatewayControl()), int32_t>::value ?
        sender.pollGatewayControl() : NI_INVALID_STATE;
}

template<class Sender>
int32_t NetSenderControlTest::progress(Sender& sender, long selected)
{
    (void)sender;
    (void)selected;
    return NI_NOT_SUPPORTED;
}