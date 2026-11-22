require 'json'
require 'digest'
require 'securerandom'
require 'time'
require 'net/http'
require 'bigdecimal'
class FrontendObservabilityService
  PREFIX=RedisKeys::FRONTEND_PREFIX
  DIMS=%w[project app environment release route action metric device browser page_size].freeze
  DIRTY="local t=redis.call('TIME'); local now=tonumber(t[1])*1000+math.floor(tonumber(t[2])/1000); local revision=math.max(now,tonumber(redis.call('GET',KEYS[2]) or '0')+1); redis.call('SET',KEYS[2],revision); for i=1,#ARGV do redis.call('ZADD',KEYS[1],revision,ARGV[i]) end; return revision"
  BUCKET="if(value=0,0,1+toUInt32(floor(log(1+value*if(metric='CLS',1000,1))/log(1.01))))"
  class << self
    def key(name)=PREFIX+name
    def decimal(value)
      raw=BigDecimal(value.to_s).to_s('F')
      raw=raw[0...-1] while raw.include?('.')&&raw.end_with?('0')
      raw.end_with?('.') ? raw[0...-1] : raw
    end
    def signature(c)
      a=c['alerts'];[a['enabled'].to_s,a['windowMinutes'],a['minSamples'],a['consecutiveWindows'],a['thresholds'].sort.map{|m,v|m+'='+decimal(v)}.join(','),c['projects'].select{|r|r['enabled']}.map{|r|r['id']}.sort.join(',')].join(';')
    end
    def redis = RedisConn.conn
    def iso(ms)=Time.at(ms/1000.0).utc.iso8601(3)
    def config(force=false)
      return @config if !force&&@config&&Time.now.to_f-@config_at<10
      row=MonFrontendConfig.find_by(id:1);@config=row ? FrontendObservability.config(row.config.is_a?(String) ? JSON.parse(row.config) : row.config) : FrontendObservability.defaults;@config_at=Time.now.to_f;@config
    end
    def save_config(raw)
      value=FrontendObservability.config(raw);row=MonFrontendConfig.find_or_initialize_by(id:1);row.config=value;row.update_time=Time.now.utc;row.create_time ||= Time.now.utc;row.save!;@config=value;@config_at=Time.now.to_f;value
    end
    # Native CH HTTP: only fixed internal table/SQL strings; all input values use CH typed parameters.
    def execute(sql,params={},read:true)
      uri=URI(Env.clickhouse_url.sub(%r{/\z},'')+'/');qs={database:Env.clickhouse_database,date_time_input_format:'best_effort',async_insert:0};params.each{|k,v|qs['param_'+k.to_s]=v};uri.query=URI.encode_www_form(qs)
      req=Net::HTTP::Post.new(uri);req['X-ClickHouse-User']=Env.clickhouse_user;req['X-ClickHouse-Key']=Env.clickhouse_password;req.body=sql+(read ? ' FORMAT JSONEachRow' : '')
      response=Net::HTTP.start(uri.host,uri.port,use_ssl:uri.scheme=='https',open_timeout:3,read_timeout:8,write_timeout:8){|http|http.request(req)}
      unless response.code.to_i.between?(200,299)
        warn "[FrontendObservability] CH HTTP #{response.code}: #{response.body.to_s.byteslice(0,1000)}"
        raise ApiException.new('性能存储暂不可用',503)
      end
      read ? response.body.lines.reject{|l|l.strip.empty?}.map{|l|JSON.parse(l)} : nil
    rescue StandardError=>e
      warn e.full_message;raise
    end
    def insert(table,rows)
      return if rows.empty?;execute("INSERT INTO #{table} FORMAT JSONEachRow\n"+rows.map{|r|JSON.generate(r)}.join("\n"),{},read:false)
    end
    def ingest(raw,source,own)
      b=FrontendObservability.batch(raw);raise ApiException.new('来源未开启前端采集',403) unless FrontendObservability.allowed(config,b['project'],source,own)
      rows=b['events'].map{|e|{'occurred_at'=>iso(e['occurredAt']),'updated_at'=>e['updatedAt'],'id'=>e['id'],'project'=>b['project'],'app'=>b['app'],'environment'=>b['environment'],'release'=>b['release'],'session_id'=>b['sessionId'],'metric'=>e['metric'],'value'=>e['value'],'sample_class'=>e['sampleClass'],'sample_rate'=>e['sampleRate'],'route'=>e['route'],'action'=>e['action'],'device'=>e['device'],'browser'=>e['browser'],'page_size'=>e['pageSize'],'status'=>e['status'],'request_id'=>e['requestId'],'trace_id'=>e['traceId'],'payload'=>JSON.generate(e)}}
      insert('mon_frontend_event',rows);redis.eval(DIRTY,keys:[key('dirty'),key('revision')],argv:b['events'].map{|e|(e['occurredAt']/3600000).floor*3600}.uniq);{'accepted'=>rows.size}
    end
    def filters(q,p)
      clauses=[];%w[project app environment route action metric release device browser].each{|f|next if q[f].nil?||q[f]=='';p[f]=q[f];clauses<<"`#{f}`={#{f}:String}"};if q.key?('pageSize');p['pageSize']=q['pageSize'];clauses<<'page_size={pageSize:UInt16}';end;clauses.empty? ? '1' : clauses.join(' AND ')
    end
    def events(q)
      FrontendObservability.invalid('明细仅保留30天') if q['hours']>720;FrontendObservability.invalid('明细排序无效') if q['sort']&&!%w[occurredAt value].include?(q['sort'])
      p={'start'=>iso(Time.now.to_f*1000-q['hours']*3600000),'end'=>iso(Time.now.to_f*1000),'limit'=>q['limit'],'offset'=>(q['page']-1)*q['limit']};where=filters(q,p)+' AND occurred_at>=parseDateTime64BestEffort({start:String}) AND occurred_at<=parseDateTime64BestEffort({end:String})'
      if q['sampleClass']&&q['sampleClass']!='';p['sampleClass']=q['sampleClass'];where+=' AND sample_class={sampleClass:String}';end;sort=q['sort']=='value' ? 'value' : 'occurred_at';order=q['order'].upcase
      rows=execute("SELECT payload,project,app,environment,release,session_id AS sessionId FROM mon_frontend_event FINAL WHERE #{where} ORDER BY #{sort} #{order},occurred_at #{order},id #{order},project,app,environment LIMIT {limit:UInt32} OFFSET {offset:UInt32}",p);total=execute("SELECT count() AS total FROM mon_frontend_event FINAL WHERE #{where}",p)
      {'rows'=>rows.map{|r|JSON.parse(r.delete('payload')).merge(r)},'total'=>total.first.fetch('total',0).to_i}
    end
    def quantile(f)
      b="histogram.1[indexOf(arrayCumSum(histogram.2),arrayFirst(x->x>=ceil(count*#{f}),arrayCumSum(histogram.2)))]";"least(max,if(#{b}=0,0,(pow(1.01,#{b})-1)/if(metric='CLS',1000,1)))"
    end
    def aggregate(source,group)="SELECT #{group},sum(n) AS count,sum(failures) AS errorCount,max(maximum) AS max,sumMap(buckets,counts) AS histogram FROM (#{source}) GROUP BY #{group}"
    def numeric(rows)
      rows.each{|r|r['hour']=r.delete('hourLabel') if r.key?('hourLabel')}
      rows.map{|r|r['count']=r['count'].to_i;r['pageSize']=r.delete('page_size').to_i if r.key?('page_size');if r['metric']=='http';r['errorCount']=r['errorCount'].to_i;r['errorRate']=r['count']>0 ? r['errorCount'].to_f/r['count'] : 0;else;r['errorCount']=nil;r['errorRate']=nil;end;%w[p50 p75 p95 max poorCount].each{|k|r[k]=r[k].to_f if r.key?(k)};r}
    end
    def summary(q)
      sort=q['sort']||'p95';FrontendObservability.invalid('汇总排序无效') unless %w[p75 p95 count max poorCount errorCount errorRate pageSize].include?(sort);sort='page_size' if sort=='pageSize';c=config;p={'startHour'=>((Time.now.to_i-q['hours']*3600)/3600)*3600,'endHour'=>(Time.now.to_i/3600)*3600,'limit'=>q['limit'],'offset'=>(q['page']-1)*q['limit']};where=filters(q,p);dims=DIMS.join(',');fields=DIMS.map{|f|"h.`#{f}` AS `#{f}`"}.join(',')
      source="SELECT h.hour AS hour,#{fields},h.count AS n,h.error_count AS failures,h.maximum AS maximum,h.buckets AS buckets,h.counts AS counts FROM mon_frontend_hourly AS h FINAL INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL WHERE hour>=toDateTime({startHour:UInt32},'UTC') AND hour<=toDateTime({endHour:UInt32},'UTC')) AS c ON h.hour=c.hour AND h.revision=c.revision WHERE h.hour>=toDateTime({startHour:UInt32},'UTC') AND h.hour<=toDateTime({endHour:UInt32},'UTC') AND #{where}"
      grouped=aggregate(source,dims);pct="#{quantile(0.5)} AS p50,#{quantile(0.75)} AS p75,#{quantile(0.95)} AS p95";threshold='1e100';c['alerts']['thresholds'].each{|m,v|p['threshold_'+m]=v;threshold="if(metric='#{m}',{threshold_#{m}:Float64},#{threshold})"};poor="arraySum(arrayMap((b,n)->if(least(max,if(b=0,0,(pow(1.01,b)-1)/if(metric='CLS',1000,1)))>#{threshold},n,0),histogram.1,histogram.2)) AS poorCount"
      rows=execute("SELECT #{dims},count,errorCount,if(metric='http',errorCount/count,NULL) AS errorRate,max,#{pct},#{poor} FROM (#{grouped}) ORDER BY #{sort} #{q['order'].upcase},#{dims} LIMIT {limit:UInt32} OFFSET {offset:UInt32}",p);total=execute("SELECT count() AS total FROM (#{grouped})",p)
      trend=execute("SELECT formatDateTime(hour,'%Y-%m-%dT%H:%i:%SZ','UTC') AS hourLabel,project,app,environment,page_size,metric,count,errorCount,#{pct} FROM (#{aggregate(source,'hour,project,app,environment,page_size,metric')}) ORDER BY hour,project,app,environment,metric LIMIT 60001",p)
      releases=execute("SELECT project,app,environment,page_size,release,metric,count,errorCount,#{pct} FROM (#{aggregate(source,'project,app,environment,page_size,release,metric')}) ORDER BY count DESC,project,app,environment,release,metric LIMIT 201",p)
      {'rows'=>numeric(rows),'total'=>total.first.fetch('total',0).to_i,'trend'=>numeric(trend.first(60000)),'releases'=>numeric(releases.first(200)),'alerts'=>alerts(c,q).select{|r|r['state']=='breach'},'capabilities'=>{'rawRetentionDays'=>30,'hourlyRetentionDays'=>180,'rawMaxHours'=>720,'histogramRelativeError'=>0.01,'histogramResolutionMs'=>0.01,'clsResolution'=>0.00001,'source'=>'hourly_baseline','aggregationIntervalSeconds'=>10,'aggregationLagSeconds'=>nil,'pendingHours'=>redis.zcard(key('dirty')),'rollupErrors'=>redis.hgetall(key('rollup_errors')).map{|h,e|{'hour'=>Time.at(h.to_i).utc.iso8601,'error'=>e}},'trendTruncated'=>trend.size>60000,'releaseTruncated'=>releases.size>200,'timeRange'=>'utc_hour_buckets'}}
    end
    def maintain
      token=SecureRandom.hex(16);return unless redis.set(key('lease'),token,nx:true,ex:60)
      begin
        begin;rebuild;rescue StandardError=>e;warn e.full_message;end
        publish_alerts(token) if redis.get(key('lease'))==token
        cleanup if redis.get(key('lease'))==token
      ensure
        redis.eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('DEL',KEYS[1]) end return 0",keys:[key('lease')],argv:[token])
      end
    end
    def rebuild
      chosen=redis.zrange(key('dirty'),0,1023,with_scores:true).find{|h,_r|(redis.zscore(key('retry'),h)||0)<=Time.now.to_i};return unless chosen;hour,revision=chosen.map(&:to_i)
      if hour<Time.now.to_i-30*86400;redis.hset(key('rollup_errors'),hour,'明细已过期无法重建');redis.zrem(key('dirty'),hour);redis.zrem(key('retry'),hour);return;end
      begin
        dims=DIMS.join(',');rows=execute("SELECT #{dims},#{BUCKET} AS bucket,count() AS n,countIf(metric='http' AND(status=0 OR status>=400 OR JSONExtractString(payload,'attribution','phase')='error')) AS failures,max(value) AS maximum FROM mon_frontend_event FINAL WHERE occurred_at>=toDateTime({hour:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND sample_class='baseline' GROUP BY #{dims},bucket LIMIT 100001",{'hour'=>hour,'end'=>hour+3600});raise '小时分桶超限' if rows.size>100000;groups={}
        rows.each do |r|
          k=DIMS.map{|f|r[f]}.join("\0");unless groups[k];raise '小时分组超限' if groups.size>=10000;groups[k]=r.slice(*DIMS).merge('hour'=>Time.at(hour).utc.iso8601,'revision'=>revision,'count'=>0,'error_count'=>0,'maximum'=>0,'buckets'=>[],'counts'=>[]);end
          g=groups[k];g['count']+=r['n'].to_i;g['error_count']+=r['failures'].to_i;g['maximum']=[g['maximum'],r['maximum'].to_f].max;g['buckets']<<r['bucket'].to_i;g['counts']<<r['n'].to_i
        end
        groups.each_value{|g|pairs=g['buckets'].zip(g['counts']).sort_by(&:first);g['buckets']=pairs.map(&:first);g['counts']=pairs.map(&:last)};raise '小时快照超限' if JSON.generate(groups.values).bytesize>16*1024*1024
        insert('mon_frontend_hourly',groups.values);insert('mon_frontend_hour_commit',[{'hour'=>Time.at(hour).utc.iso8601,'revision'=>revision}]);redis.eval("local current=redis.call('ZSCORE',KEYS[1],ARGV[1]);if current and tonumber(current)<=tonumber(ARGV[2]) then return redis.call('ZREM',KEYS[1],ARGV[1]) end return 0",keys:[key('dirty')],argv:[hour,revision]);redis.zrem(key('retry'),hour);redis.hdel(key('rollup_errors'),hour)
      rescue StandardError=>e
        redis.zadd(key('retry'),Time.now.to_i+60,hour);redis.hset(key('rollup_errors'),hour,e.message.byteslice(0,256));redis.expire(key('rollup_errors'),31*86400);raise
      end
      redis.hkeys(key('rollup_errors')).each{|h|redis.hdel(key('rollup_errors'),h) if h.to_i<Time.now.to_i-31*86400}
    end
    def histogram(hist,max,metric)
      target=(hist.sum{|b,n|n}*0.75).ceil;count=0;hist.sort_by(&:first).each{|b,n|count+=n;return [max,b==0 ? 0 : (1.01**b-1)/(metric=='CLS' ? 1000 : 1)].min if count>=target};0
    end
    def identity(row)=%w[project app environment route action metric pageSize].map{|f|row[f]}.join("\0")
    def alerts(c,q=nil)
      return [] unless c['enabled']&&c['alerts']['enabled'];a=c['alerts'];width=a['windowMinutes']*60;ending=(Time.now.to_i/width)*width;p={'start'=>ending-width*a['consecutiveWindows'],'end'=>ending,'window'=>width};where=q ? filters(q,p) : "environment='production'"
      rows=execute("SELECT project,app,environment,route,action,metric,page_size AS pageSize,intDiv(toUnixTimestamp(occurred_at),{window:UInt32})*{window:UInt32} AS window,#{BUCKET} AS bucket,count() AS n,max(value) AS maximum FROM mon_frontend_event FINAL WHERE sample_class='baseline' AND occurred_at>=toDateTime({start:UInt32},'UTC') AND occurred_at<toDateTime({end:UInt32},'UTC') AND #{where} GROUP BY project,app,environment,route,action,metric,page_size,window,bucket LIMIT 100001",p);raise '告警维度超限' if rows.size>100000;groups={};projects=c['projects'].select{|r|r['enabled']}.map{|r|r['id']}
      rows.each do |r|
        next unless a['thresholds'].key?(r['metric'])&&projects.include?(r['project']);g=groups[identity(r)]||={'row'=>r.slice(*%w[project app environment route action metric pageSize]),'windows'=>{}};w=g['windows'][r['window']]||={'hist'=>[],'max'=>0,'count'=>0};w['hist']<<[r['bucket'].to_i,r['n'].to_i];w['max']=[w['max'],r['maximum'].to_f].max;w['count']+=r['n'].to_i
      end
      groups.values.filter_map do |g|
        ws=g['windows'].values;next if ws.size!=a['consecutiveWindows']||ws.any?{|w|w['count']<a['minSamples']};r=g['row'];values=ws.map{|w|histogram(w['hist'],w['max'],r['metric'])};threshold=a['thresholds'][r['metric']];bad=values.count{|v|v>threshold};next unless bad==0||bad==values.size;r.merge('pageSize'=>r['pageSize'].to_i,'threshold'=>threshold,'count'=>ws.sum{|w|w['count']},'p75'=>values.max,'state'=>bad>0 ? 'breach' : 'healthy','windowEnd'=>Time.at(ending).utc.iso8601,'windows'=>a['consecutiveWindows'])
      end.sort_by{|r|identity(r)}
    end
    def publish_alerts(token)
      c=config;return unless c['enabled']&&c['alerts']['enabled'];a=c['alerts'];signature=signature(c);state_round=Digest::SHA256.hexdigest(signature)+':'+(Time.now.to_i/(a['windowMinutes']*60)).to_s;round=state_round+':'+(redis.get(key('revision'))||'0');return if redis.get(key('alert_round'))==round
      states=redis.hgetall(key('alert_states'));oldest=states.keys.sort_by{|k|states[k].split(':').last.to_i};oldest.first([1000,states.size-9000].max).each{|k|redis.hdel(key('alert_states'),k);states.delete(k)} if states.size>=10000
      alerts(c).each do |r|
        return unless redis.eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('EXPIRE',KEYS[1],60) end return 0",keys:[key('lease')],argv:[token])==1
        id=Digest::SHA256.hexdigest(identity(r))[0,32];prefix=state_round+':'+r['state']+':';next if states[id]&.start_with?(prefix)
        if !states.key?(id)&&states.size>=10000;states.keys.sort_by{|k|states[k].split(':').last.to_i}.first(1000).each{|k|redis.hdel(key('alert_states'),k);states.delete(k)};end
        record=MonFrontendAlert.find_by(id:id);if r['state']=='breach'||record;record||=MonFrontendAlert.new(id:id);record.assign_attributes(state:r['state'],payload:r,updated_at:Time.now.utc);record.save!;end
        states[id]=prefix+Time.now.to_i.to_s;redis.hset(key('alert_states'),id,states[id]);redis.expire(key('alert_states'),31*86400)
      end
      redis.eval("if redis.call('GET',KEYS[1])==ARGV[1] then return redis.call('SET',KEYS[2],ARGV[2],'EX',86400) end return 0",keys:[key('lease'),key('alert_round')],argv:[token,round]);ids=MonFrontendAlert.where(state:'healthy').where('updated_at < ?',Time.now.utc-30*86400).order(:updated_at,:id).limit(1000).pluck(:id);MonFrontendAlert.where(id:ids,state:'healthy').where('updated_at < ?',Time.now.utc-30*86400).delete_all unless ids.empty?
    end
    def history(q)
      b=MonFrontendAlert.all;%w[project app environment].each{|f|b=b.where("JSON_UNQUOTE(JSON_EXTRACT(`payload`,'$.#{f}')) = ?",q[f]) if q[f]&&q[f]!=''};b=b.where(state:q['state']) if q['state']&&q['state']!='';total=b.count;rows=b.order(updated_at: :desc,id: :asc).offset((q['page']-1)*q['limit']).limit(q['limit']);{'rows'=>rows.map{|r|(r.payload.is_a?(String) ? JSON.parse(r.payload) : r.payload).merge('id'=>r.id,'updatedAt'=>r.updated_at.utc.iso8601(3))},'total'=>total}
    end
    def cleanup
      round=(Time.now.to_i/3600).to_s;return if redis.get(key('cleanup_round'))==round;redis.set(key('cleanup_round'),round,ex:172800)
      rows=execute('SELECT toUnixTimestamp(h.hour) AS bucketHour,c.revision AS committedRevision FROM mon_frontend_hourly AS h INNER JOIN (SELECT hour,revision FROM mon_frontend_hour_commit FINAL) AS c ON h.hour=c.hour WHERE h.revision<c.revision AND h.hour<toStartOfHour(now()) AND h.hour>=now()-INTERVAL 30 DAY GROUP BY h.hour,c.revision ORDER BY h.hour DESC LIMIT 24');clauses=rows.map{|r|"(hour=toDateTime(#{r['bucketHour'].to_i},'UTC') AND revision<#{r['committedRevision'].to_i})"};execute('DELETE FROM mon_frontend_hourly WHERE '+clauses.join(' OR ')+' SETTINGS lightweight_deletes_sync=0',{},read:false) unless clauses.empty?
    end
  end
end
