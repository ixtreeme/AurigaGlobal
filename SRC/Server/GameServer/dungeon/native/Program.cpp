#include "Program.hpp"
#include "../../ecs/map/MapIndex.hpp"
#include <algorithm>
#include <charconv>
#include <iomanip>
#include <sstream>

namespace auriga::dungeon::native {
const Value& First(const Value& v){if(v.kind==Value::Kind::Tuple){static const Value nil;if(!v.table||v.table->entries.empty())return nil;return v.table->entries.front().second;}return v;}
bool Truth(const Value& value){const auto& v=First(value);return v.kind!=Value::Kind::Nil&&(v.kind!=Value::Kind::Boolean||v.numeric!=0);}
double Number(const Value& value){const auto& v=First(value);if(v.kind!=Value::Kind::Number||!std::isfinite(v.numeric))throw std::runtime_error("Native dungeon expected a finite number");return v.numeric;}
std::string String(const Value& value){const auto& v=First(value);if(v.kind==Value::Kind::String)return v.text;if(v.kind==Value::Kind::Number){std::ostringstream s;s<<std::setprecision(16)<<v.numeric;return s.str();}if(v.kind==Value::Kind::Boolean)return v.numeric?"true":"false";if(v.kind==Value::Kind::Nil)return "nil";throw std::runtime_error("Native dungeon expected text");}
bool Equal(const Value& a,const Value& b){const auto& x=First(a);const auto& y=First(b);if(x.kind!=y.kind)return false;switch(x.kind){case Value::Kind::Nil:return true;case Value::Kind::Number:case Value::Kind::Boolean:return x.numeric==y.numeric;case Value::Kind::String:return x.text==y.text;default:return x.table==y.table;}}
Value At(const Value& value,const Value& key){const auto& v=First(value);if(!v.table)return {};for(const auto& [k,item]:v.table->entries)if(Equal(k,key))return item;return {};}
void Put(Value& v,const Value& key,Value item){if(v.kind!=Value::Kind::Table||!v.table)throw std::runtime_error("Native dungeon expected a table");for(auto& [k,old]:v.table->entries)if(Equal(k,key)){old=std::move(item);return;}v.table->entries.emplace_back(key,std::move(item));}
Value MakeTable(std::initializer_list<std::pair<Value,Value>> entries){Value v;v.kind=Value::Kind::Table;v.table=std::make_shared<Table>();v.table->entries=entries;return v;}
Value Tuple(std::vector<Value> values){Value v;v.kind=Value::Kind::Tuple;v.table=std::make_shared<Table>();for(std::size_t i=0;i<values.size();++i)v.table->entries.emplace_back(Value(static_cast<std::int64_t>(i+1)),std::move(values[i]));return v;}
std::vector<Value> Unpack(std::initializer_list<Value> values,std::size_t size){std::vector<Value> out;std::size_t n=0;for(const auto& v:values){if(++n==values.size()&&v.kind==Value::Kind::Tuple&&v.table){for(const auto& [k,item]:v.table->entries)out.push_back(item);}else out.push_back(First(v));}out.resize(size);return out;}
std::vector<std::pair<Value,Value>> IPairs(const Value& v){std::vector<std::pair<Value,Value>> out;for(int i=1;i<=10000;++i){auto item=At(v,Value(i));if(item.kind==Value::Kind::Nil)return out;out.emplace_back(Value(i),std::move(item));}throw std::runtime_error("Native dungeon table iteration limit");}
std::vector<Value> Range(Value a,Value b,Value step){double first=Number(a),last=Number(b),delta=Number(step);if(delta==0)throw std::runtime_error("Native dungeon zero range step");std::vector<Value> out;for(double i=first;delta>0?i<=last:i>=last;i+=delta){if(out.size()>=10000)throw std::runtime_error("Native dungeon range limit");out.emplace_back(i);}return out;}
Value Length(const Value& v){if(First(v).kind==Value::Kind::String)return Value(static_cast<std::int64_t>(First(v).text.size()));return Value(static_cast<std::int64_t>(IPairs(v).size()));}
Value Format(std::initializer_list<Value> values){if(values.size()==0)return Value("");auto it=values.begin();const auto format=String(*it++);std::string out;for(std::size_t i=0;i<format.size();++i){if(format[i]!='%'){out+=format[i];continue;}if(++i<format.size()&&format[i]=='%'){out+='%';continue;}bool zero=false;unsigned width=0;if(i<format.size()&&format[i]=='0'){zero=true;++i;}while(i<format.size()&&format[i]>='0'&&format[i]<='9'){width=width*10+format[i++]-'0';if(width>64)throw std::runtime_error("Native dungeon format width");}if(i>=format.size()||it==values.end())throw std::runtime_error("Native dungeon format argument mismatch");std::ostringstream cell;if(width)cell<<std::setfill(zero?'0':' ')<<std::setw(width);switch(format[i]){case 's':cell<<String(*it++);break;case 'd':case 'i':cell<<static_cast<std::int64_t>(Number(*it++));break;default:throw std::runtime_error("Unsupported native dungeon format directive");}out+=cell.str();if(out.size()>16384)throw std::runtime_error("Native dungeon format size");}return Value(std::move(out));}
Value& Context::Global(std::string_view name){return globals[std::string(name)];}
bool Context::Awaiter::await_ready(){auto immediate=context->host.Immediate(*context,operation,arguments);if(!immediate)return false;result->value=std::move(*immediate);return true;}
void Context::Awaiter::await_suspend(std::coroutine_handle<> continuation){auto weak=std::weak_ptr<Context>(context);auto state=result;context->host.Begin(*context,operation,std::move(arguments),[state,weak,continuation](Value value){const auto current=weak.lock();if(!state->alive||!current||current->cancelled||!current->host.Current(*current))return;state->value=std::move(value);continuation.resume();});}
std::vector<const Handler*> EligibleHandlers(Context& context,Event event,std::string_view target){
    std::vector<const Handler*> out;
    for(const auto& handler:Programs())if(handler.script==context.script&&handler.event==event&&handler.target==target&&(!ecs::map::IsPrivateIndex(context.map)||ecs::map::TemplateIndex(context.map)==handler.map)&&handler.condition(context))out.push_back(&handler);
    return out;
}

}
