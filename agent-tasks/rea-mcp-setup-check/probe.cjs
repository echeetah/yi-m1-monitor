// Real MCP stdio probe of the registered server. Does not execute camera code.
const fs = require('node:fs');
const path = require('node:path');
const { createRequire } = require('node:module');
const readline = require('node:readline');
const pkgRequire = createRequire('/private/tmp/yi-m1-rea-npm-cache/_npx/ad9a3fdbcad992c6/node_modules/rea-agents/package.json');
const { Client } = pkgRequire('@modelcontextprotocol/client');
const { StdioClientTransport } = pkgRequire('@modelcontextprotocol/client/stdio');
const dir = __dirname;
const config = JSON.parse(fs.readFileSync(path.join(dir,'server-config.json'),'utf8'));
const env = {...config.env};
for (const key of ['PATH','HOME','TMPDIR','LANG']) if (process.env[key]) env[key]=process.env[key];
const transport = new StdioClientTransport({command:config.command,args:config.args,env,stderr:'pipe'});
transport.stderr?.on('data', chunk => fs.appendFileSync(path.join(dir,'server-stderr.txt'),chunk));
const client = new Client({name:'yi-m1-mcp-install-verification',version:'1.0'});
function save(name,result) {fs.writeFileSync(path.join(dir,name),JSON.stringify(result,null,2)+'\n');}
async function main() {
  await client.connect(transport,{timeout:30000});
  const inventory=await client.listTools();
  save('tools.json',inventory);
  const selected=inventory.tools.filter(t=>['open_binary','close_binary','analyze_function','binary_session'].includes(t.name));
  const readiness={server:client.getServerVersion(),protocol:client.getNegotiatedProtocolVersion(),tool_count:inventory.tools.length,selected_tools:selected};
  save('initialize.json',readiness);
  process.stdout.write(JSON.stringify({...readiness,selected_tools:selected.map(t=>({name:t.name,inputSchema:t.inputSchema}))})+'\n');
  const lines=readline.createInterface({input:process.stdin,crlfDelay:Infinity});
  let sequence=0;
  for await (const line of lines) {
    if (line.trim()==='exit') break;
    try {
      const req=JSON.parse(line);
      const result=await client.callTool(req,{timeout:240000});
      const filename=String(++sequence).padStart(2,'0')+'-'+req.name+'.json';
      save(filename,result);
      process.stdout.write(JSON.stringify({saved:filename,isError:result.isError??false,result_preview:JSON.stringify(result.structuredContent??result.content).slice(0,1000)})+'\n');
    } catch(error) {
      process.stdout.write(JSON.stringify({error:String(error)})+'\n');
    }
  }
}
main().catch(error=>{process.exitCode=1;process.stdout.write(JSON.stringify({fatal:String(error)})+'\n');}).finally(async()=>{
  try {await client.close();} finally {await transport.close();}
});
