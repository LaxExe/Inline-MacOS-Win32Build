#pragma once

#include <fstream>
#include <string>

inline constexpr char kFlickerTyped[] = "so teh people recieve it definately becuase thier peopel tommorow seperate teh wierd adress ";
inline constexpr char kFlickerFixed[] = "So the people receive it definitely because their people tomorrow separate the weird address ";

// A page that watches itself being corrected. A fix is under way from its first deletion until the text ends in a
// space again; every animation frame in between is a frame in which the user could see a half-fixed word.
// busyMs makes each key press cost that much page time, as it does in heavy web apps.
// The first letter is ignored: a browser that is still waking up cannot say what precedes it, so that word is left alone.
// The window title reports "fix:<count> half:<frames> avg:<us> max:<us> text:<right|wrong>;".
inline void writeFlickerPage(const std::string& path, int busyMs) {
    std::ofstream(path) << R"(<!doctype html><title>loading</title><textarea id=t autofocus spellcheck=false rows=8 cols=60></textarea>
<script>
const busy=)" << busyMs << R"(,want=")" << kFlickerFixed << R"(";let fixing=false,start=0,n=0,half=0,sum=0,max=0,last='';
t.onkeydown=()=>{const e=performance.now()+busy;while(performance.now()<e);};
t.oninput=()=>{const v=t.value,now=performance.now();
  if(!fixing&&v.length<last.length){fixing=true;start=now;}
  else if(fixing&&v.endsWith(' ')){fixing=false;n++;const d=now-start;sum+=d;if(d>max)max=d;}
  last=v;};
(function frame(){if(fixing)half++;requestAnimationFrame(frame);})();
setInterval(()=>{document.title='fix:'+n+' half:'+half+' avg:'+Math.round(1000*sum/(n||1))+' max:'+Math.round(1000*max)+' text:'+(t.value.slice(1).startsWith(want.slice(1))?'right':'wrong '+t.value.slice(0,120))+';';},200);
</script>)";
}
