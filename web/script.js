// API 설정
const CHANNEL_ID = '_______'; 
const READ_API_KEY = '_________________';
const WRITE_API_KEY = '_________________';

let latestData = {}; 

// 탭 전환 함수
function switchTab(tab) {
    document.getElementById('tab-dashboard').className = tab === 'dashboard' ? 'tab-btn tab-active' : 'tab-btn tab-inactive';
    document.getElementById('tab-menu').className = tab === 'menu' ? 'tab-btn tab-active' : 'tab-btn tab-inactive';
    document.getElementById('content-dashboard').className = tab === 'dashboard' ? '' : 'hidden';
    document.getElementById('content-menu').className = tab === 'menu' ? '' : 'hidden';
}

// 데이터 가져오기 함수
async function fetchData() {
    try {
        const response = await fetch(`https://api.thingspeak.com/channels/${CHANNEL_ID}/feeds/last.json?api_key=${READ_API_KEY}`);
        latestData = await response.json();
        updateUI(latestData);
    } catch (e) {
        console.error("데이터 통신 오류", e);
    }
}

function updateUI(data) {
    const avail = parseInt(data.field1) || 0;
    const total = parseInt(data.field6) || 10;

    // 잔여 좌석 그래프
    document.getElementById('available-seats').innerText = avail;
    document.getElementById('total-seats').innerText = total;
    const percent = Math.min((avail / total) * 100, 100);
    document.getElementById('seat-chart').style.background = `conic-gradient(#f3982d ${percent}%, #eee ${percent}%)`;

    // 혼잡도 그래프
    const congestion = parseInt(data.field5) || 1;
    const barG = document.getElementById('bar-green');
    const barO = document.getElementById('bar-orange');
    const barR = document.getElementById('bar-red');
    const label = document.getElementById('congestion-label');
    const badge = document.getElementById('status-badge');

    barG.style.backgroundColor = '#eee'; barO.style.backgroundColor = '#eee'; barR.style.backgroundColor = '#eee';

    if (congestion === 1) {
        barG.style.backgroundColor = '#2ecc71';
        label.innerText = '여유'; label.style.color = '#2ecc71';
        badge.innerText = '여유로운 편'; badge.style.backgroundColor = '#2ecc71';
    } else if (congestion === 2) {
        barG.style.backgroundColor = '#2ecc71'; barO.style.backgroundColor = '#f3982d';
        label.innerText = '보통'; label.style.color = '#f3982d';
        badge.innerText = '원활한 편'; badge.style.backgroundColor = '#f3982d';
    } else {
        barG.style.backgroundColor = '#2ecc71'; barO.style.backgroundColor = '#f3982d'; barR.style.backgroundColor = '#e74c3c';
        label.innerText = '혼잡'; label.style.color = '#e74c3c';
        badge.innerText = '자리 부족'; badge.style.backgroundColor = '#e74c3c';
    }

    // 예약 버튼 함수 (0:빈자리 / 1:사용중 / 2:유예 / 3:예약됨)
    updateButton('btn-t1', data.field2, data.field7);
    updateButton('btn-t2', data.field3, data.field8);
}

function updateButton(btnId, stateField, reserveField) {
    const btn = document.getElementById(btnId);

    if (reserveField === '1') {
        btn.disabled = true; btn.style.backgroundColor = "#9b59b6";
    } else if (stateField === '0') {
        btn.disabled = false; btn.style.backgroundColor = "#3498db";
    } else {
        btn.disabled = true; btn.style.backgroundColor = "#e74c3c";
    }
}

// 데이터 내보내기 함수
async function reserveTable(tableNum) {
    if(confirm(`테이블 ${tableNum}을(를) 예약하시겠습니까?`)) {
        const f1 = latestData.field1 || 0; const f2 = latestData.field2 || 0;
        const f3 = latestData.field3 || 0; const f4 = latestData.field4 || 0;
        const f5 = latestData.field5 || 0; const f6 = latestData.field6 || 150;
        const f7 = tableNum === 1 ? '1' : (latestData.field7 || '0');
        const f8 = tableNum === 2 ? '1' : (latestData.field8 || '0');

        const url = `https://api.thingspeak.com/update?api_key=${WRITE_API_KEY}&field1=${f1}&field2=${f2}&field3=${f3}&field4=${f4}&field5=${f5}&field6=${f6}&field7=${f7}&field8=${f8}`;
        
        try {
            await fetch(url);
            alert("예약이 완료되었습니다.");
            fetchData();
        } catch(e) {
            alert("통신 오류가 발생했습니다.");
        }
    }
}

fetchData();
setInterval(fetchData, 15000);
