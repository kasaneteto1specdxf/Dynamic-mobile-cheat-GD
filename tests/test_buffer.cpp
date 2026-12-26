#include "../src/Buffer.hpp"
#include <cassert>
#include <cstdio>
using namespace mb;
int main() {
    Buffer b;
    b.setMacro({{100,1,true,false},{120,1,false,false}});
    assert(!b.onInput({96,1,true,false}, 6, true));      // рано: держим
    assert(b.due(99).empty());
    auto d = b.due(100); assert(d.size()==1 && d[0].down);
    assert(!b.onInput({117,1,false,false}, 6, true));    // раннее отпускание
    assert(b.due(120).size()==1);
    b.reset(); assert(b.onInput({103,1,true,false}, 6, true));   // поздно: сразу
    b.reset(); assert(b.onInput({80,1,true,false}, 6, true));    // вне окна
    b.reset(); assert(b.onInput({96,1,true,false}, 6, false));   // вне процентов
    b.reset(); assert(b.onInput({96,1,true,true}, 6, true));     // другой игрок
    b.reset();                                                    // быстрый тап
    assert(!b.onInput({94,1,true,false}, 6, true));
    assert(!b.onInput({96,1,false,false}, 6, true));
    d = b.due(200); assert(d.size()==2 && d[0].tick==100 && d[1].tick==102);
    b.reset(); assert(b.due(1000).empty());
    std::puts("all tests passed");
}
