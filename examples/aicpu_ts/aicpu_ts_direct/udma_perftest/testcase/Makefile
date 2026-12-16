# -----------------------------------------------------------------------------------------------------------
# Copyright (c) 2026 Huawei Technologies Co., Ltd.
# This program is free software, you can redistribute it and/or modify it under the terms and conditions of
# CANN Open Software License Agreement Version 2.0 (the "License");
# Please refer to the License for details.
# THIS SOFTWARE IS PROVIDED ON AN "AS IS" BASIS, WITHOUT WARRANTIES OF ANY KIND, EITHER EXPRESS OR IMPLIED.
# See LICENSE in the root of the software repository for the full text of the License.
# -----------------------------------------------------------------------------------------------------------

ifndef ASCEND_HOME_PATH
    $(error "ASCEND_HOME_PATH is not set, please ensure CANN is properly installed and source /path/to/Ascend/cann/set_env.sh")
endif

CXXFLAGS := -std=c++17 \
-DHOST_COMPILE \
    -Werror \
    -fstack-protector-strong \
    -fPIE -pie \
    -O2 \
    -s \
    -Wl,-z,relro \
    -Wl,-z,now \
    -Wl,-z,noexecstack

SOURCES = main.cc
ASCEND_INC_DIR = ${ASCEND_HOME_PATH}/include
ASCEND_LIB_DIR = ${ASCEND_HOME_PATH}/lib64
CUSTOM_UDMA_PERFTEST_INC_DIR = ${ASCEND_HOME_PATH}/opp/vendors/cust/include
CUSTOM_UDMA_PERFTEST_LIB_DIR = ${ASCEND_HOME_PATH}/opp/vendors/cust/lib64
ASCEND_DEVICE_LIB_DIR = ${ASCEND_LIB_DIR}/device/lib64

LIBS = -L$(ASCEND_LIB_DIR) -lacl_rt \
    -L${CUSTOM_UDMA_PERFTEST_LIB_DIR} -lasccomm_custom_udma_perftest \
    -lhcomm \
    -L${ASCEND_HOME_PATH}/asc/lib64 -lasccomm_cpu
INCS = -I$(ASCEND_INC_DIR) -I${CUSTOM_UDMA_PERFTEST_INC_DIR} -I$(CURDIR)/../../utils
TARGET = custom_udma_perftest

all:
	g++ $(CXXFLAGS) $(SOURCES) $(INCS) $(LIBS) -o ${TARGET}
	@echo "${TARGET} compile completed"

test: all
	export LD_LIBRARY_PATH=${CUSTOM_UDMA_PERFTEST_LIB_DIR}:${ASCEND_HOME_PATH}/asc/lib64:${LD_LIBRARY_PATH}:${ASCEND_DEVICE_LIB_DIR}; \
	./$(TARGET)

clean:
	rm -f ${TARGET}

.PHONY: all test clean
