#pragma once

// Minimal call-queue contract verified against the installed L4D2 retail
// materialsystem.dll. Keep this declaration in the shared SDK: queued render
// contexts expose ICallQueue through IMatRenderContext::GetCallQueue().
class IRefCounted
{
public:
    virtual int AddRef() = 0;
    virtual int Release() = 0;
};

class CFunctor : public IRefCounted
{
public:
    virtual ~CFunctor() = default;
    virtual void operator()() = 0;

    // Present in the retail base object even though release builds do not use
    // the debug serial-number path.
    unsigned int m_nUserID = 0;
};

class ICallQueue
{
public:
    // QueueFunctorInternal takes ownership of one added reference. Callers
    // retain their original reference and must release it after this returns.
    void QueueFunctor(CFunctor* functor)
    {
        if (!functor) return;
        functor->AddRef();
        QueueFunctorInternal(functor);
    }

private:
    // Retail CCallQueueExternal<CMatQueuedRenderContext> has exactly this one
    // virtual slot. Do not add a virtual destructor.
    virtual void QueueFunctorInternal(CFunctor* functor) = 0;
};
