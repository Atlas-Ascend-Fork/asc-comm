# SIMD接口

SIMD点对点通信接口类，支持通过`ChannelHandle`提交读、写、写通知、原子操作和归约写任务，以及通过`batch_handle`进行批量提交（UB_CTP与UBoE协议支持单通道或多通道批量，RoCE协议仅支持单通道批量）。
