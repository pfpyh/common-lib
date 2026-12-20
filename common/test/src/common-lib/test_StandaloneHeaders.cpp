/**********************************************************************
MIT License

Copyright (c) 2026 Park Younghwan
**********************************************************************/

// Regression test: every public header must compile standalone with
// C++17, without relying on include order or build-system definitions
// beyond the platform detection in CommonHeader.hpp.
#include <gtest/gtest.h>

#include "common/CommonHeader.hpp"
#include "common/ErrorCode.hpp"
#include "common/Exception.hpp"
#include "common/Factory.hpp"
#include "common/Logger.hpp"
#include "common/NonCopyable.hpp"
#include "common/Observer.hpp"
#include "common/Singleton.hpp"
#include "common/asio/AsyncEventBroker.hpp"
#include "common/asio/AsyncEventTransport.hpp"
#include "common/asio/AsyncTcp.hpp"
#include "common/asio/AsyncUdp.hpp"
#include "common/asio/IOContext.hpp"
#include "common/communication/Event.hpp"
#include "common/communication/EventFrame.hpp"
#include "common/communication/EventTransport.hpp"
#include "common/communication/Message.hpp"
#include "common/communication/Socket.hpp"
#include "common/communication/serial/BaseSerial.hpp"
#include "common/communication/serial/Uart.hpp"
#include "common/container/LockFreeWorkQueue.hpp"
#include "common/container/SizedQueue.hpp"
#include "common/container/WorkQueue.hpp"
#include "common/lifecycle/Application.h"
#include "common/lifecycle/Resource.hpp"
#include "common/threading/Runnable.hpp"
#include "common/threading/TaskExecutor.hpp"
#include "common/threading/Thread.hpp"
#include "common/threading/Timer.hpp"
#include "common/utils/Misc.hpp"
#include "common/utils/String.hpp"

namespace common::test
{
TEST(test_StandaloneHeaders, public_headers_compile)
{
    // Reference the static helper so -Werror=unused-function stays quiet.
    (void)common::lifecycle::get_app_name();
    SUCCEED();
}
} // namespace common::test
