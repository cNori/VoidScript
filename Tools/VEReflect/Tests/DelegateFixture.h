#pragma once
#include <functional>
#include <vector>
template<class... P> class Delegate
{
    std::vector<std::function<void(P...)>> callbacks;
public:
    template<class F> void Bind(F callback) {callbacks.emplace_back(callback);}
    void operator()(P... values) const {for(const auto& callback:callbacks)callback(values...);}
};
using Action = Delegate<>;
struct DelegatePoint {float X;float Y;};
enum class DelegateKey { One=1, Two=2 };
enum class DelegateClose { User=1 };
struct DelegatePayload {int Value;};
using PointDelegate = Delegate<const DelegatePoint&>;
using KeyDelegate = Delegate<DelegateKey>;
using CloseDelegate = Delegate<DelegateClose,bool&>;
struct DelegateFixture
{
    Action Shown;
    Action Hidden;
    Delegate<DelegatePoint> Resized;
    PointDelegate MouseMove;
    KeyDelegate KeyDown;
    Delegate<const DelegatePoint&,DelegateKey> MouseDown;
    Delegate<const DelegatePoint&,float> MouseWheel;
    Delegate<const DelegatePoint&,int> TouchDown;
    Delegate<DelegatePayload*,const DelegatePoint&,DelegateKey&> DragDrop;
    Delegate<const DelegatePoint&,DelegateKey&,bool&> HitTest;
    Delegate<DelegateKey,bool&> LeftButtonHit;
    CloseDelegate Closing;
    Delegate<float> Update;
};
