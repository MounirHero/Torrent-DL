#pragma once
#include <ps5/klog.h>
#ifndef LOG_DEBUG
#define LOG_DEBUG(fmt,...)  klog_printf("[ninep] " fmt "\n",##__VA_ARGS__)
#define LOG_ERROR(fmt,...)  klog_printf("[ninep:E] " fmt "\n",##__VA_ARGS__)
#define LOG_WARN(fmt,...)   klog_printf("[ninep:W] " fmt "\n",##__VA_ARGS__)
#define LOG_INFO(fmt,...)   klog_printf("[ninep] " fmt "\n",##__VA_ARGS__)
#endif
