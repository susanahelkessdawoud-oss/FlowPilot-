#ifndef FP_ERR_H
#define FP_ERR_H

/* Common return codes. 0 = success, negative = failure. */
enum {
    FP_OK = 0,
    FP_ENOMEM = -1,
    FP_EINVAL = -2,
    FP_ENOTFOUND = -3,
    FP_EEXIST = -4,
    FP_ECYCLE = -5,
    FP_EIO = -6,
    FP_EPROTO = -7,
    FP_ETOOBIG = -8,
    FP_EBUSY = -9,
    FP_EDB = -10,
    FP_EAGAIN = -11,
    FP_EEOF = -12
};

const char *fp_strerror(int code);

#endif
