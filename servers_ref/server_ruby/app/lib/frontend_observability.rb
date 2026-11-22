require 'json'
require 'uri'
module FrontendObservability
  METRICS = %w[LCP INP CLS FCP TTFB route_ready action http longtask loaf dom_nodes vue_components].freeze
  module_function
  def invalid(message='性能字段无效') = raise(ApiException.new(message,400))
  def object(value)
    invalid unless value.is_a?(Hash); value
  end
  def text(value,max,empty=false)
    invalid unless value.is_a?(String) && (empty || !value.empty?) && value.bytesize<=max && !value.match?(/[\x00-\x1f\x7f]/); value
  end
  def id(value,max,empty=false)
    value=text(value,max,empty); invalid unless value.empty? || value.match?(/\A[A-Za-z0-9][A-Za-z0-9_.:-]*\z/); value
  end
  def number(value,min,max,integer=false)
    invalid unless value.is_a?(Numeric) && value.finite? && value>=min && value<=max && (!integer || value==value.to_i); integer ? value.to_i : value
  end
  def boolean(value)
    invalid unless value==true || value==false; value
  end
  def origin(value)
    u=URI.parse(value); invalid('来源必须为 HTTP(S) Origin') unless %w[http https].include?(u.scheme) && u.host && !u.userinfo && ['', '/'].include?(u.path) && !u.query && !u.fragment
    "#{u.scheme}://#{u.hostname.include?(':') ? '['+u.hostname+']' : u.hostname.downcase}#{u.port==u.default_port ? '' : ':'+u.port.to_s}"
  rescue URI::InvalidURIError, TypeError
    invalid('来源无效')
  end
  def defaults
    {'enabled'=>true,'projects'=>[{'id'=>'qadmin','name'=>'qadmin','enabled'=>true,'origins'=>[]}],'alerts'=>{'enabled'=>true,'minSamples'=>20,'windowMinutes'=>15,'consecutiveWindows'=>2,'thresholds'=>{'INP'=>200,'LCP'=>2500,'CLS'=>0.1,'route_ready'=>2000,'action'=>1000,'http'=>2000}}}
  end
  def config(raw)
    v=object(raw);a=object(v['alerts']);ps=v['projects'];invalid unless ps.is_a?(Array)&&ps.size.between?(1,32);ids=[]
    projects=ps.map do |item|
      p=object(item);key=id(p['id'],64);invalid('项目重复') if ids.include?(key);ids<<key;os=p['origins'];invalid unless os.is_a?(Array)&&os.size<=20
      {'id'=>key,'name'=>text(p['name'],128),'enabled'=>boolean(p['enabled']),'origins'=>os.map{|x|origin(text(x,256))}.uniq}
    end
    thresholds=object(a['thresholds']).transform_values{|x|number(x,0.000001,86400000)};invalid unless (thresholds.keys-METRICS).empty?
    {'enabled'=>boolean(v['enabled']),'projects'=>projects,'alerts'=>{'enabled'=>boolean(a['enabled']),'minSamples'=>number(a['minSamples'],2,100000,true),'windowMinutes'=>number(a['windowMinutes'],5,60,true),'consecutiveWindows'=>number(a['consecutiveWindows'],2,4,true),'thresholds'=>thresholds}}
  end
  def allowed(config,project,source,own)
    p=config['projects'].find{|x|x['id']==project};return false unless config['enabled']&&p&&p['enabled'];source=origin(source);own=origin(own);p['origins'].empty? ? source==own : p['origins'].include?(source)
  rescue ApiException
    false
  end
  def metadata(value,numeric)
    v=value.nil? ? {} : object(value);invalid if v.size>(numeric ? 12 : 16)
    v.each{|k,x|id(k,64); if numeric;number(x,0,86400000);elsif x.is_a?(Numeric);number(x,-86400000,86400000);elsif x!=true&&x!=false;text(x,256,true);end};invalid if JSON.generate(v).bytesize>4096;v
  end
  def batch(raw)
    v=object(raw);es=v['events'];invalid unless es.is_a?(Array)&&es.size.between?(1,50);ids=[];now=(Time.now.to_f*1000).floor
    out={'project'=>id(v['project'],64),'app'=>id(v['app'],32),'environment'=>id(v['environment'],32),'release'=>text(v['release'],128,true),'sessionId'=>id(v['sessionId'],128)}
    out['events']=es.map do |item|
      e=object(item);key=id(e['id'],128);invalid if ids.include?(key);ids<<key;t=number(e['occurredAt'],now-29*86400000,now+60000,true);updated=number(e['updatedAt'],t,now+60000,true)
      invalid unless METRICS.include?(e['metric'])&&%w[baseline diagnostic].include?(e['sampleClass'])&&%w[desktop mobile tablet unknown].include?(e['device']);route=text(e['route'],256);invalid unless route.start_with?('/')&&!route.match?(/[?#]/)
      caps=e['capabilities'].nil? ? [] : e['capabilities'];invalid unless caps.is_a?(Array)&&caps.size<=20;caps.each{|x|text(x,64)}
      {'id'=>key,'occurredAt'=>t,'updatedAt'=>updated,'metric'=>e['metric'],'value'=>number(e['value'],0,86400000),'sampleClass'=>e['sampleClass'],'sampleRate'=>number(e['sampleRate'],Float::MIN,1),'route'=>route,'action'=>id((e['action'].nil? ? '' : e['action']),128,true),'device'=>e['device'],'browser'=>id(e['browser'],32),'pageSize'=>number((e['pageSize'].nil? ? 0 : e['pageSize']),0,1000,true),'status'=>number((e['status'].nil? ? 0 : e['status']),0,65535,true),'requestId'=>id((e['requestId'].nil? ? '' : e['requestId']),128,true),'traceId'=>id((e['traceId'].nil? ? '' : e['traceId']),128,true),'durationParts'=>metadata(e['durationParts'],true),'attribution'=>metadata(e['attribution'],false),'capabilities'=>caps}
    end;out
  end
  def query(input)
    q={'project'=>'qadmin','environment'=>'production','hours'=>24,'page'=>1,'limit'=>50,'order'=>'desc'}
    {'project'=>64,'app'=>32,'environment'=>32,'action'=>128,'browser'=>32}.each{|k,m|q[k]=id(input[k],m,!%w[project environment].include?(k)) if input.key?(k)}
    {'route'=>256,'release'=>128}.each{|k,m|q[k]=text(input[k],m,true) if input.key?(k)}
    {'hours'=>[1,4320],'page'=>[1,10000],'limit'=>[1,1000],'pageSize'=>[0,1000]}.each{|k,r|next unless input.key?(k);invalid unless input[k].is_a?(String)&&input[k].match?(/\A\d+\z/);q[k]=number(input[k].to_i,*r,true)}
    {'metric'=>['']+METRICS,'device'=>['','desktop','mobile','tablet','unknown'],'sampleClass'=>['','baseline','diagnostic'],'sort'=>%w[occurredAt value p75 p95 count max poorCount errorCount errorRate pageSize],'order'=>%w[asc desc],'state'=>['','breach','healthy']}.each{|k,choices|next unless input.key?(k);invalid unless choices.include?(input[k]);q[k]=input[k]};q
  end
end
