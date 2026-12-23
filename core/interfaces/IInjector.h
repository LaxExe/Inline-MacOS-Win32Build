#pragma once

#include "core/injection/injection_op.h"

class IInjector {
public:
    virtual ~IInjector() = default;
    virtual void start() = 0;
    virtual void stop() = 0;
    // Applies op synchronously. Returns false if the OS refused it, in which case nothing was typed and the
    // caller must let the user's original key through.
    virtual bool executeImmediate(const InjectionOp& op) = 0;
    virtual void clearQueue() = 0;
    virtual void enqueue(const InjectionOp& op) = 0;
    virtual void setValidToken(InjectionOp::Source source, int token) = 0;
};
